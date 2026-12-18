#include "Horo/Foundation/Logging/LogContext.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Runtime/Save/RuntimeSaveSession.h"
#include "SaveCaptureSnapshotTestUtils.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace Horo::Runtime {
    namespace {
        using namespace CaptureTestSupport;

        struct Value final {
            std::byte value{0x31};
            std::thread::id owner{std::this_thread::get_id()};
            std::vector<std::string> published;
            int captures{};
        };

        struct Store final {
            std::mutex mutex;
            RuntimeSaveSnapshot snapshot;
        };

        class Writer final : public IRuntimeSaveWriter {
        public:
            explicit Writer(std::shared_ptr<Store> store) : store(std::move(store)) {}

            Result<void> Prepare(const RuntimeSaveSnapshot &snapshot, const CancellationToken &token) override {
                preparedThread = std::this_thread::get_id();
                prepareDiagnosticsSuppressed = Log::DiagnosticsSuppressed();
                if (started) {
                    started->set_value();
                    while (release.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready &&
                           !token.IsCancellationRequested()) {
                    }
                }
                if (failPrepare)
                    return Result<void>::Failure(Error{ErrorCode{"game.save.prepare_failed"}});
                candidate = snapshot;
                return Result<void>::Success();
            }

            Result<void> Commit() override {
                ++commits;
                commitDiagnosticsSuppressed = Log::DiagnosticsSuppressed();
                if (failCommit)
                    return Result<void>::Failure(Error{ErrorCode{"game.save.commit_uncertain"}});
                std::lock_guard lock(store->mutex);
                store->snapshot = candidate;
                return Result<void>::Success();
            }

            std::shared_ptr<Store> store;
            RuntimeSaveSnapshot candidate;
            std::thread::id preparedThread;
            std::shared_ptr<std::promise<void>> started;
            std::shared_future<void> release;
            bool failPrepare{};
            bool failCommit{};
            bool prepareDiagnosticsSuppressed{};
            bool commitDiagnosticsSuppressed{};
            int commits{};
        };

        class Prepared final : public ICanonicalRestorePreparedState {};

        class Receipt final : public IStagedRestoreParticipant {
        public:
            Receipt(StagedRestoreParticipantRequirement requirement, std::byte value, std::shared_ptr<Value> live, bool fail)
                : requirement_(std::move(requirement)), saved_(value), live_(std::move(live)), fail_(fail) {}

            const StagedRestoreParticipantRequirement &Requirement() const noexcept override {
                return requirement_;
            }

            Result<void> Decode(const StagedRestoreContext &) override {
                return Check();
            }

            Result<void> Validate(const StagedRestoreContext &) override {
                return Check();
            }

            Result<void> Instantiate(const StagedRestoreContext &) override {
                return Check();
            }

            const ICanonicalRestorePreparedState *PreparedState() const noexcept override {
                return &prepared_;
            }

            Result<void> ApplyState(const ICanonicalRestoreDependencyLookup &) override {
                if (fail_)
                    return Result<void>::Failure(Error{ErrorCode{"game.restore.invalid_state"}});
                return Check();
            }

            Result<void> FixupReferences(const ICanonicalRestoreDependencyLookup &) override {
                return Check();
            }

            void PublishPrepared() noexcept override {
                live_->value = saved_;
                live_->published.push_back(requirement_.participant.Value());
            }

            void RollbackPrepared() noexcept override {
                rolledBack = true;
            }

            bool rolledBack{};

        private:
            Result<void> Check() const {
                return std::this_thread::get_id() == live_->owner ? Result<void>::Success()
                                                                  : Result<void>::Failure(MakeError(SaveErrors::ThreadAffinityViolation));
            }

            StagedRestoreParticipantRequirement requirement_;
            std::byte saved_;
            std::shared_ptr<Value> live_;
            bool fail_{};
            Prepared prepared_;
        };

        class Source final : public IRuntimeSaveRestoreSource {
        public:
            Source(std::shared_ptr<Store> store, std::shared_ptr<Value> value) : store_(std::move(store)), value_(std::move(value)) {}

            Result<RuntimeSaveRestoreStaging> Stage(const StagedRestoreContext &, const SaveParticipantRegistrySnapshot &,
                                                    const CancellationToken &) override {
                stagedThread = std::this_thread::get_id();
                diagnosticsSuppressed = Log::DiagnosticsSuppressed();
                RuntimeSaveSnapshot snapshot;
                {
                    std::lock_guard lock(store_->mutex);
                    snapshot = store_->snapshot;
                }
                if (!snapshot.IsValid())
                    return Result<RuntimeSaveRestoreStaging>::Failure(MakeError(SaveErrors::CompositionObjectMissing));
                RuntimeSaveRestoreStaging staging;
                // Reverse order proves the existing canonical restore planner, not input ordering, controls publication.
                for (auto it = snapshot.Records().rbegin(); it != snapshot.Records().rend(); ++it) {
                    const auto &record = it->Record();
                    staging.participants.push_back(
                        std::make_unique<Receipt>(StagedRestoreParticipantRequirement{record.participant, record.schemaVersion,
                                                                                      SaveParticipantScope::RuntimeScene},
                                                  it->Segment(0)[0], value_, fail));
                }
                return Result<RuntimeSaveRestoreStaging>::Success(std::move(staging));
            }

            bool fail{};
            bool diagnosticsSuppressed{};
            std::thread::id stagedThread;

        private:
            std::shared_ptr<Store> store_;
            std::shared_ptr<Value> value_;
        };

        class TestClock final : public Clock {
        public:
            std::function<void()> onSample;

            Duration MonotonicNow() const override {
                if (onSample)
                    onSample();
                return {};
            }
        };

        struct Fixture final {
            TestClock clock;
            JobSystem jobs{JobSystemConfig{.workerCount = 1, .maxQueuedJobs = 4}};
            CanonicalStateParticipantRegistry registry;
            std::shared_ptr<Value> value = std::make_shared<Value>();
            std::shared_ptr<Store> store = std::make_shared<Store>();
            std::unique_ptr<SaveCaptureBarrier> barrier;
            SaveParticipantRegistrySnapshot participants;
            RuntimeSaveCaptureProvenance provenance;
            SaveRuntimeGeneration generation;
            std::unique_ptr<RuntimeSaveSession> session;
            std::array<std::size_t, 5> owners{};

            Fixture() {
                barrier = SaveCaptureBarrier::Create(1390, clock, 8).Value();
                const std::array names{"game.b", "host.jobs", "host.scene", "host.subsystem", "game.a"};
                const std::array domains{SaveBarrierDomain::FixedSimulation, SaveBarrierDomain::Jobs, SaveBarrierDomain::SceneMutation,
                                         SaveBarrierDomain::Subsystem, SaveBarrierDomain::Subsystem};
                for (std::size_t i = 0; i < names.size(); ++i) {
                    owners[i] = barrier->Register(Participant(names[i]), domains[i]).Value();
                    REQUIRE(barrier->PublishReadiness(owners[i], {.value = 41}).HasValue());
                }
                for (const auto &[name, suffix] : std::array{std::pair{"game.b", 2}, std::pair{"game.a", 1}}) {
                    const auto record = Test::Id<SaveRecordId>(suffix);
                    auto descriptor = Descriptor(name, {record});
                    descriptor.roles = SaveParticipantRole::Capture | SaveParticipantRole::Restore;
                    Register(registry, descriptor,
                             std::make_shared<CallbackCaptureAdapter>(
                                 [live = value, record](const CanonicalCaptureContext &, ICanonicalCaptureSink &sink) {
                        if (std::this_thread::get_id() != live->owner)
                            return Result<CanonicalCaptureDisposition>::Failure(MakeError(SaveErrors::ThreadAffinityViolation));
                        ++live->captures;
                        auto written = sink.WriteCopied(record, std::span(&live->value, 1));
                        if (written.HasError())
                            return Result<CanonicalCaptureDisposition>::Failure(written.ErrorValue());
                        return Result<CanonicalCaptureDisposition>::Success(CanonicalCaptureDisposition::Captured);
                    }, std::make_shared<int>()));
                }
                participants = registry.Snapshot().Value();
                provenance = Provenance(participants);
                generation = {1, provenance.sceneIncarnation, participants.Generation()};
                session = RuntimeSaveSession::Create(jobs, *barrier, participants, generation).Value();
                value->published.reserve(8);
            }

            void BindNetwork(const std::shared_ptr<IRuntimeNetworkSaveHost> &host) {
                session = RuntimeSaveSession::CreateSharedWorld(host, jobs, *barrier, participants, generation).Value();
            }

            ~Fixture() {
                session.reset();
                jobs.Shutdown(ShutdownPolicy::Cancel);
            }

            SaveOperationDescriptor Operation(OperationId id, SaveOperationKind kind) {
                return {.operation = id, .kind = kind, .maximumCompletionCallbacks = 4};
            }

            Result<void> Pump() {
                return session->CommitAtSafePoint(RuntimePhase::CommitDeferredLifecycleChanges, generation, provenance);
            }

            void Finish(const RuntimeSaveRequest &request) {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
                while ((!request.Operation().Snapshot()->IsTerminal() || !session->IsSettled()) &&
                       std::chrono::steady_clock::now() < deadline) {
                    auto pumped = Pump();
                    if (pumped.HasError() && !request.Operation().Snapshot()->IsTerminal())
                        FAIL(pumped.ErrorValue().message);
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                REQUIRE(request.Operation().Snapshot()->IsTerminal());
                REQUIRE(session->IsSettled());
            }

            RuntimeSaveRequest Save(OperationId id = 1) {
                auto saved = session->Save(Operation(id, SaveOperationKind::Save), std::make_shared<Writer>(store));
                REQUIRE(saved.HasValue());
                return std::move(saved).Value();
            }
        };

        /** @brief Test aggregate owner retains the same real registered staging and original producer; no synthetic operation. */
        class Handoff final : public IRuntimeSaveRestoreHandoff {
        public:
            Result<void> Accept(RuntimeSavePreparedRestore &prepared) override {
                ++calls;
                calledOn = std::this_thread::get_id();
                context = prepared.context;
                if (fault == 1) {
                    diagnosticsSuppressed = Log::DiagnosticsSuppressed();
                    Log::Logger::WriteEmergency("save.test.handoff", Log::Level::Error, "private-staged-handoff");
                    return Result<void>::Failure(
                        Error{.code = ErrorCode{"game.restore.handoff_failed"}, .message = "private-staged-handoff"});
                }
                if (fault == 2)
                    throw std::runtime_error{"handoff before transfer"};
                if (fault == 3)
                    return Result<void>::Success();
                packet.emplace(std::move(prepared));
                if (fault == 4)
                    throw std::runtime_error{"handoff after transfer"};
                return Result<void>::Success();
            }

            void Cancel() noexcept override {
                ++cancelled;
                if (packet)
                    (void)packet->operation.RequestShutdownCancellation();
            }

            bool IsSettled() const noexcept override {
                return !packet.has_value();
            }

            /** @brief Runs the existing real staged transaction only when this owner explicitly publishes it. */
            Result<void> Activate(const SaveRuntimeGeneration generation) {
                auto created = StagedRestoreTransaction::Create(packet->context, std::move(packet->operation), packet->participants,
                                                                std::move(packet->staging.participants));
                if (created.HasError())
                    return Result<void>::Failure(created.ErrorValue());
                auto transaction = std::move(created).Value();
                if (packet->staging.references) {
                    const auto bound = transaction.SetReferenceResolver(std::move(packet->staging.references));
                    if (bound.HasError())
                        return bound;
                }
                auto result = transaction.Prepare();
                if (result.HasValue())
                    result = transaction.Activate({generation.registry, generation.runtime, generation.scene});
                if (!deferRetirement)
                    packet.reset();
                return result;
            }

            /** @brief Explicitly retires the original uncommitted producer and actual detached receipt leases. */
            void Retire() {
                REQUIRE(packet);
                (void)packet->operation.RequestShutdownCancellation();
                (void)packet->operation.ObserveCancellation();
                packet.reset();
            }

            std::optional<RuntimeSavePreparedRestore> packet;
            StagedRestoreContext context;
            std::thread::id calledOn;
            unsigned calls{}, cancelled{}, fault{};
            bool deferRetirement{};
            bool diagnosticsSuppressed{};
        };

        /** @brief Produces the actual registered captured state before testing an owner-safe alternate restore path. */
        void SaveForHandoff(Fixture &fixture) {
            const auto saved = fixture.Save();
            fixture.Finish(saved);
            REQUIRE(fixture.session->Acknowledge().HasValue());
            fixture.value->value = std::byte{0x7f};
        }

        /** @brief Waits only inside this bounded test until worker settlement reaches the actual owner handoff. */
        void AwaitHandoff(Fixture &fixture, const Handoff &handoff) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
            while (handoff.calls == 0 && std::chrono::steady_clock::now() < deadline) {
                (void)fixture.Pump();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            REQUIRE(handoff.calls == 1);
        }

        class NetworkHost final : public IRuntimeNetworkSaveHost {
        public:
            explicit NetworkHost(const Value &live) : live_(live) {}

            NetworkSaveCheckpoint Observe(OperationId) const noexcept override {
                return checkpoint;
            }

            void PublishResynchronization(OperationId operation) noexcept override {
                publishedOperation = operation;
                publishedRoots = live_.published.size();
                ++publications;
            }

            NetworkSaveCheckpoint checkpoint{.session = 2,
                                             .checkpoint = 3,
                                             .protocol = 4,
                                             .checkpointProtocol = 4,
                                             .authority = NetworkSaveAuthority::ServerQuiesced};
            OperationId publishedOperation{};
            std::size_t publishedRoots{};
            unsigned publications{};

        private:
            const Value &live_;
        };

        TEST_CASE("Shared world admission rejects clients and mismatched or active peers before staging", "[save][session][network]") {
            Fixture fixture;
            auto host = std::make_shared<NetworkHost>(*fixture.value);
            fixture.BindNetwork(host);
            const auto source = std::make_shared<Source>(fixture.store, fixture.value);
            const auto load = [&] {
                return fixture.session->Load(fixture.Operation(2, SaveOperationKind::Load), source);
            };
            SECTION("Missing host cannot fall back to offline world access") {
                RequireError(RuntimeSaveSession::CreateSharedWorld(nullptr, fixture.jobs, *fixture.barrier, fixture.participants,
                                                                   fixture.generation),
                             SaveErrors::CompositionUnsupported);
            }
            SECTION("Client has no world capture or restore authority") {
                host->checkpoint.authority = NetworkSaveAuthority::Client;
                RequireError(fixture.session->Save(fixture.Operation(1, SaveOperationKind::Save), std::make_shared<Writer>(fixture.store)),
                             SaveErrors::PolicyCapabilityUnsupported);
                RequireError(load(), SaveErrors::PolicyCapabilityUnsupported);
            }
            SECTION("Checkpoint belongs to another protocol") {
                ++host->checkpoint.checkpointProtocol;
                RequireError(load(), SaveErrors::CommandIncompatible);
            }
            SECTION("Peers have not paused replication") {
                host->checkpoint.authority = NetworkSaveAuthority::ServerLive;
                RequireError(load(), SaveErrors::LifecycleUnavailable);
            }
            SECTION("The host disconnected") {
                host->checkpoint.session = 0;
                RequireError(load(), SaveErrors::GenerationStale);
            }
            SECTION("An external handoff cannot bypass publication") {
                RequireError(fixture.session->Load(fixture.Operation(2, SaveOperationKind::Load), source, std::make_shared<Handoff>()),
                             SaveErrors::CompositionUnsupported);
            }
            CHECK(source->stagedThread == std::thread::id{});
            CHECK(fixture.value->captures == 0);
            CHECK(host->publications == 0);
        }

        TEST_CASE("Shared world capture rechecks the checkpoint at the owner barrier", "[save][session][network]") {
            Fixture fixture;
            auto host = std::make_shared<NetworkHost>(*fixture.value);
            fixture.BindNetwork(host);
            const auto saved = fixture.Save();
            ++host->checkpoint.checkpoint;
            fixture.Finish(saved);
            REQUIRE(saved.Operation().Snapshot()->state == SaveOperationState::Failed);
            CHECK(fixture.value->captures == 0);
            CHECK(host->publications == 0);
        }

        TEST_CASE("Shared world replication waits for all restore participants and the original session", "[save][session][network]") {
            Fixture fixture;
            auto host = std::make_shared<NetworkHost>(*fixture.value);
            fixture.BindNetwork(host);
            const auto saved = fixture.Save();
            fixture.Finish(saved);
            REQUIRE(saved.Operation().Snapshot()->state == SaveOperationState::Completed);
            REQUIRE(fixture.session->Acknowledge().HasValue());
            auto source = std::make_shared<Source>(fixture.store, fixture.value);
            SECTION("Fully published state starts one resynchronization") {
                const auto loaded = fixture.session->Load(fixture.Operation(2, SaveOperationKind::Load), source).Value();
                fixture.Finish(loaded);
                REQUIRE(loaded.Operation().Snapshot()->state == SaveOperationState::Completed);
                CHECK(host->publications == 1);
                CHECK(host->publishedOperation == 2);
                CHECK(host->publishedRoots == 2);
            }
            SECTION("Failed loads do not announce a new world") {
                SECTION("Session replaced before the commit gate") {
                    const auto loaded = fixture.session->Load(fixture.Operation(2, SaveOperationKind::Load), source).Value();
                    ++host->checkpoint.session;
                    fixture.Finish(loaded);
                    REQUIRE(loaded.Operation().Snapshot()->state == SaveOperationState::Failed);
                }
                SECTION("Participant preparation failed") {
                    source->fail = true;
                    const auto loaded = fixture.session->Load(fixture.Operation(2, SaveOperationKind::Load), source).Value();
                    fixture.Finish(loaded);
                    REQUIRE(loaded.Operation().Snapshot()->state == SaveOperationState::Failed);
                }
                CHECK(fixture.value->published.empty());
                CHECK(host->publications == 0);
            }
        }

        TEST_CASE("Load presentation releases gameplay only after the actual aggregate owner settles", "[save][session][presentation]") {
            Fixture fixture;
            SaveForHandoff(fixture);
            auto handoff = std::make_shared<Handoff>();
            const auto request =
                fixture.session
                    ->Load(fixture.Operation(2, SaveOperationKind::Load), std::make_shared<Source>(fixture.store, fixture.value), handoff,
                           {.surface = SaveLoadSurface::Overlay, .audio = SaveLoadAudio::DuckGameplay})
                    .Value();
            AwaitHandoff(fixture, *handoff);
            {
                const auto overlay = fixture.session->LoadPresentation(request, fixture.generation).Value();
                CHECK(overlay.operation == request.Operation().Id());
                CHECK(overlay.disposition == SaveLoadDisposition::Loading);
                CHECK(overlay.audio == SaveLoadAudio::DuckGameplay);
                CHECK(overlay.surface == SaveLoadSurface::Overlay);
                CHECK(overlay.HoldsGameplay());
                CHECK(overlay.ClockPolicy() == SaveLoadClockPolicy::UnscaledPresentation);
            }
            // Closing the overlay has no authority over the transferred restore operation.
            CHECK_FALSE(request.Operation().Snapshot()->cancellationRequested);
            CHECK(fixture.value->value == std::byte{0x7f});
            handoff->deferRetirement = true;
            REQUIRE(handoff->Activate(fixture.generation).HasValue());
            const auto settling = fixture.session->LoadPresentation(request, fixture.generation).Value();
            CHECK(settling.disposition == SaveLoadDisposition::Settling);
            CHECK(settling.HoldsGameplay());
            handoff->packet.reset();
            const auto activated = fixture.session->LoadPresentation(request, fixture.generation).Value();
            CHECK(activated.stage == SaveOperationStage::ApplyingState);
            CHECK(activated.disposition == SaveLoadDisposition::Activated);
            CHECK(activated.surface == SaveLoadSurface::None);
            CHECK(activated.audio == SaveLoadAudio::Preserve);
            CHECK_FALSE(activated.HoldsGameplay());
            CHECK(activated.ClockPolicy() == SaveLoadClockPolicy::ReleaseWithFreshBaseline);
            CHECK(fixture.value->value == std::byte{0x31});
            REQUIRE(fixture.session->Acknowledge().HasValue());
            CHECK(fixture.session->LoadPresentation(request, fixture.generation).HasError());
        }

        TEST_CASE("Load failure policy releases only a preserved usable prior world", "[save][session][presentation]") {
            for (const auto fallback : {SaveLoadFailurePolicy::PreserveActiveRuntime, SaveLoadFailurePolicy::NoActiveRuntime,
                                        SaveLoadFailurePolicy::RecoveryFlow}) {
                Fixture fixture;
                SaveForHandoff(fixture);
                auto source = std::make_shared<Source>(fixture.store, fixture.value);
                source->fail = true;
                const auto request =
                    fixture.session
                        ->Load(fixture.Operation(2, SaveOperationKind::Load), source, {},
                               {.surface = SaveLoadSurface::LoadingScreen, .audio = SaveLoadAudio::PauseGameplay, .failure = fallback})
                        .Value();
                fixture.Finish(request);
                const auto failed = fixture.session->LoadPresentation(request, fixture.generation).Value();
                CHECK(failed.state == SaveOperationState::Failed);
                CHECK(fixture.value->published.empty());
                CHECK(fixture.value->value == std::byte{0x7f});
                if (fallback == SaveLoadFailurePolicy::PreserveActiveRuntime) {
                    CHECK(failed.disposition == SaveLoadDisposition::ReturnToGame);
                    CHECK_FALSE(failed.HoldsGameplay());
                } else {
                    CHECK(failed.HoldsGameplay());
                    CHECK(failed.audio == SaveLoadAudio::PauseGameplay);
                    CHECK(failed.surface == SaveLoadSurface::LoadingScreen);
                    const auto expected = fallback == SaveLoadFailurePolicy::NoActiveRuntime ? SaveLoadDisposition::NoActiveRuntime
                                                                                             : SaveLoadDisposition::RecoveryRequired;
                    CHECK(failed.disposition == expected);
                }
            }
        }

        TEST_CASE("Load cancellation waits for retirement and uncertain activation requires recovery", "[save][session][presentation]") {
            Fixture fixture;
            SaveForHandoff(fixture);
            auto handoff = std::make_shared<Handoff>();
            const auto request =
                fixture.session
                    ->Load(fixture.Operation(2, SaveOperationKind::Load), std::make_shared<Source>(fixture.store, fixture.value), handoff,
                           {.failure = SaveLoadFailurePolicy::PreserveActiveRuntime})
                    .Value();
            AwaitHandoff(fixture, *handoff);
            SECTION("Cancelled before the gate") {
                REQUIRE(request.RequestCancellation() == SaveCancellationRequestResult::Requested);
                CHECK(fixture.session->LoadPresentation(request, fixture.generation).Value().HoldsGameplay());
                handoff->Retire();
                const auto cancelled = fixture.session->LoadPresentation(request, fixture.generation).Value();
                CHECK(cancelled.state == SaveOperationState::Cancelled);
                CHECK(cancelled.disposition == SaveLoadDisposition::ReturnToGame);
                CHECK(fixture.value->value == std::byte{0x7f});
            }
            SECTION("Host lost the producer after entering the publication gate") {
                auto &producer = handoff->packet->operation;
                REQUIRE(producer.PublishProgress(SaveOperationStage::ReadyToCommit, {1, 1}) == SaveOperationTransitionResult::Applied);
                REQUIRE(producer.BeginCommit() == SaveCommitGateResult::Entered);
                handoff->packet.reset();
                REQUIRE(request.Operation().Snapshot()->commit == SaveOperationCommitOutcome::Unknown);
                const auto uncertain = fixture.session->LoadPresentation(request, fixture.generation).Value();
                CHECK(uncertain.disposition == SaveLoadDisposition::RecoveryRequired);
                CHECK(uncertain.HoldsGameplay());
            }
        }

        TEST_CASE("Headless load presentation rejects invalid or retired authority and stale generations",
                  "[save][session][presentation]") {
            Fixture fixture;
            auto source = std::make_shared<Source>(fixture.store, fixture.value);
            const auto operation = fixture.Operation(2, SaveOperationKind::Load);
            CHECK(fixture.session->Load(operation, source, {}, {.surface = static_cast<SaveLoadSurface>(255)}).HasError());
            const auto first = fixture.session->Load(operation, source).Value();
            fixture.Finish(first);
            const auto failed = fixture.session->LoadPresentation(first, fixture.generation).Value();
            CHECK(failed.surface == SaveLoadSurface::None);
            CHECK(failed.disposition == SaveLoadDisposition::NoActiveRuntime);
            CHECK(failed.HoldsGameplay());
            REQUIRE(fixture.session->Acknowledge().HasValue());
            const auto next = fixture.session->Load(fixture.Operation(3, SaveOperationKind::Load), source).Value();
            CHECK(fixture.session->LoadPresentation(first, fixture.generation).HasError());
            auto stale = fixture.generation;
            ++stale.scene;
            CHECK(fixture.session->LoadPresentation(next, stale).HasError());
            bool rejected{};
            std::jthread worker([&] {
                rejected = fixture.session->LoadPresentation(next, fixture.generation).HasError();
            });
            worker.join();
            CHECK(rejected);
            REQUIRE(fixture.session->Retire().HasValue());
            CHECK(fixture.session->LoadPresentation(next, fixture.generation).HasError());
        }

        TEST_CASE("Runtime load hands the original registered receipts and operation to one owner without early publication",
                  "[save][session][handoff]") {
            Fixture fixture;
            SaveForHandoff(fixture);
            auto handoff = std::make_shared<Handoff>();
            const auto request =
                fixture.session
                    ->Load(fixture.Operation(2, SaveOperationKind::Load), std::make_shared<Source>(fixture.store, fixture.value), handoff)
                    .Value();
            AwaitHandoff(fixture, *handoff);
            CHECK(handoff->calledOn == std::this_thread::get_id());
            CHECK(handoff->context.operation == request.Operation().Id());
            CHECK(handoff->packet->operation.Handle().Id() == request.Operation().Id());
            CHECK_FALSE(request.Operation().Snapshot()->IsTerminal());
            CHECK_FALSE(fixture.session->IsSettled());
            CHECK(fixture.value->value == std::byte{0x7f});
            CHECK(fixture.value->published.empty());
            REQUIRE(fixture.Pump().HasValue());
            CHECK(handoff->calls == 1);
            CHECK(fixture.session->Acknowledge().HasError());
            REQUIRE(handoff->Activate(fixture.generation).HasValue());
            CHECK(request.Operation().Snapshot()->state == SaveOperationState::Completed);
            CHECK(fixture.value->value == std::byte{0x31});
            CHECK(fixture.value->published == std::vector<std::string>{"game.a", "game.b"});
            CHECK(fixture.session->IsSettled());
            CHECK(fixture.session->Acknowledge().HasValue());
        }

        TEST_CASE("Runtime handoff failures before producer transfer preserve original errors and cannot publish",
                  "[save][session][handoff][failure][privacy]") {
            for (const unsigned fault : {1U, 2U, 3U}) {
                Fixture fixture;
                SaveForHandoff(fixture);
                auto handoff = std::make_shared<Handoff>();
                handoff->fault = fault;
                const auto request = fixture.session
                                         ->Load(fixture.Operation(2, SaveOperationKind::Load),
                                                std::make_shared<Source>(fixture.store, fixture.value), handoff)
                                         .Value();
                const auto emergencyBefore = Log::Logger::Statistics().emergencyRecords;
                AwaitHandoff(fixture, *handoff);
                const auto snapshot = request.Operation().Snapshot();
                REQUIRE(snapshot->terminalError);
                if (fault == 1) {
                    CHECK(handoff->diagnosticsSuppressed);
                    CHECK(Log::Logger::Statistics().emergencyRecords == emergencyBefore);
                    CHECK(snapshot->terminalError->code.Value() == "game.restore.handoff_failed");
                    CHECK(snapshot->terminalError->message == "private-staged-handoff");
                }
                CHECK_FALSE(Log::DiagnosticsSuppressed());
                CHECK(snapshot->commit == SaveOperationCommitOutcome::NotCommitted);
                CHECK(fixture.value->published.empty());
                CHECK(fixture.session->IsSettled());
                CHECK(fixture.session->Acknowledge().HasValue());
            }
        }

        TEST_CASE("Runtime handoff exception after producer transfer retains the real pending owner until actual retirement",
                  "[save][session][handoff][failure][lifecycle]") {
            Fixture fixture;
            SaveForHandoff(fixture);
            auto handoff = std::make_shared<Handoff>();
            handoff->fault = 4;
            const auto request =
                fixture.session
                    ->Load(fixture.Operation(2, SaveOperationKind::Load), std::make_shared<Source>(fixture.store, fixture.value), handoff)
                    .Value();
            AwaitHandoff(fixture, *handoff);
            CHECK(handoff->cancelled > 0);
            CHECK_FALSE(request.Operation().Snapshot()->IsTerminal());
            CHECK_FALSE(fixture.session->IsSettled());
            CHECK(fixture.session->Acknowledge().HasError());
            CHECK(fixture.value->published.empty());
            handoff->Retire();
            CHECK(request.Operation().Snapshot()->state == SaveOperationState::Cancelled);
            CHECK(fixture.session->IsSettled());
            CHECK(fixture.session->Acknowledge().HasValue());
        }

        TEST_CASE("Runtime retirement and stale generation retain handed-off ownership until its original operation settles",
                  "[save][session][handoff][lifecycle]") {
            for (const bool stale : {false, true}) {
                Fixture fixture;
                SaveForHandoff(fixture);
                auto handoff = std::make_shared<Handoff>();
                const auto request = fixture.session
                                         ->Load(fixture.Operation(2, SaveOperationKind::Load),
                                                std::make_shared<Source>(fixture.store, fixture.value), handoff)
                                         .Value();
                AwaitHandoff(fixture, *handoff);
                if (stale) {
                    auto replaced = fixture.generation;
                    ++replaced.scene;
                    CHECK(fixture.session->CommitAtSafePoint(RuntimePhase::CommitDeferredLifecycleChanges, replaced).HasError());
                } else {
                    CHECK(fixture.session->Retire().HasValue());
                }
                CHECK(handoff->cancelled > 0);
                CHECK_FALSE(fixture.session->IsSettled());
                CHECK(fixture.session->Acknowledge().HasError());
                handoff->Retire();
                CHECK(request.Operation().Snapshot()->state == SaveOperationState::Cancelled);
                CHECK(fixture.session->IsSettled());
                CHECK(fixture.session->Acknowledge().HasValue());
            }
        }

        TEST_CASE("Runtime save foundation composes real participants capture worker processing and owner-only restore",
                  "[save][session]") {
            Fixture fixture;
            auto writer = std::make_shared<Writer>(fixture.store);
            auto saved = fixture.session->Save(fixture.Operation(1, SaveOperationKind::Save), writer).Value();
            std::atomic<int> terminals{};
            REQUIRE(saved.Operation()
                        .OnCompletion([&](const SaveOperationSnapshot &) {
                ++terminals;
            }).HasValue());
            CHECK(fixture.value->captures == 0);
            CHECK(fixture.session->Save(fixture.Operation(2, SaveOperationKind::Save), writer).HasError());
            RequireError(fixture.session->CommitAtSafePoint(RuntimePhase::FixedUpdate, fixture.generation, fixture.provenance),
                         SaveErrors::SafePointInvalid);
            CHECK(fixture.value->captures == 0);
            fixture.Finish(saved);
            CHECK(saved.Operation().Snapshot()->state == SaveOperationState::Completed);
            CHECK(terminals == 1);
            CHECK(writer->preparedThread != std::this_thread::get_id());
            CHECK(writer->commits == 1);
            CHECK(writer->prepareDiagnosticsSuppressed);
            CHECK(writer->commitDiagnosticsSuppressed);
            CHECK_FALSE(Log::DiagnosticsSuppressed());
            CHECK(fixture.value->captures == 2);
            CHECK(fixture.session->LoadPresentation(saved, fixture.generation).HasError());
            REQUIRE(fixture.session->Acknowledge().HasValue());
            auto mutation = fixture.barrier->BeginMutation(fixture.owners[0]).Value();
            fixture.value->value = std::byte{0xff};
            REQUIRE(fixture.barrier->EndMutation(mutation, fixture.provenance.epoch).HasValue());
            auto source = std::make_shared<Source>(fixture.store, fixture.value);
            auto loaded = fixture.session->Load(fixture.Operation(2, SaveOperationKind::Load), source).Value();
            CHECK(fixture.value->value == std::byte{0xff});
            fixture.Finish(loaded);
            CHECK(loaded.Operation().Snapshot()->state == SaveOperationState::Completed);
            const auto activated = fixture.session->LoadPresentation(loaded, fixture.generation).Value();
            CHECK(activated.surface == SaveLoadSurface::None);
            CHECK_FALSE(activated.HoldsGameplay());
            CHECK(source->stagedThread != std::this_thread::get_id());
            CHECK(source->diagnosticsSuppressed);
            CHECK(fixture.value->value == std::byte{0x31});
            CHECK(fixture.value->published == std::vector<std::string>{"game.a", "game.b"});
        }

        TEST_CASE("Runtime save foundation defers actual mutation and cancels without capture", "[save][session]") {
            Fixture fixture;
            const auto mutation = fixture.barrier->BeginMutation(fixture.owners[0]).Value();
            auto request = fixture.Save();
            REQUIRE(fixture.Pump().HasValue());
            CHECK(fixture.value->captures == 0);
            CHECK(!request.Operation().Snapshot()->IsTerminal());
            CHECK(request.RequestCancellation() == SaveCancellationRequestResult::Requested);
            fixture.Finish(request);
            CHECK(request.Operation().Snapshot()->state == SaveOperationState::Cancelled);
            REQUIRE(fixture.session->Acknowledge().HasValue());
            REQUIRE(fixture.barrier->EndMutation(mutation, fixture.provenance.epoch).HasValue());
            auto successor = fixture.Save(2);
            fixture.Finish(successor);
            CHECK(successor.Operation().Snapshot()->state == SaveOperationState::Completed);
        }

        TEST_CASE("Runtime save foundation preserves preparation and uncertain commit errors exactly once", "[save][session]") {
            for (const bool commit : {false, true}) {
                Fixture fixture;
                auto writer = std::make_shared<Writer>(fixture.store);
                writer->failPrepare = !commit;
                writer->failCommit = commit;
                auto request = fixture.session->Save(fixture.Operation(1, SaveOperationKind::Save), writer).Value();
                std::atomic<int> terminals{};
                REQUIRE(request.Operation()
                            .OnCompletion([&](const SaveOperationSnapshot &) {
                    ++terminals;
                }).HasValue());
                fixture.Finish(request);
                const auto snapshot = request.Operation().Snapshot().value();
                CHECK(snapshot.state == SaveOperationState::Failed);
                CHECK(snapshot.terminalError->code.Value() == (commit ? "game.save.commit_uncertain" : "game.save.prepare_failed"));
                CHECK(snapshot.commit == (commit ? SaveOperationCommitOutcome::Unknown : SaveOperationCommitOutcome::NotCommitted));
                CHECK(terminals == 1);
            }
        }

        TEST_CASE("Runtime save foundation stages no live mutation on restore failure or generation retirement", "[save][session]") {
            for (const bool stale : {false, true}) {
                Fixture fixture;
                auto saved = fixture.Save();
                fixture.Finish(saved);
                REQUIRE(fixture.session->Acknowledge().HasValue());
                fixture.value->value = std::byte{0xfe};
                auto source = std::make_shared<Source>(fixture.store, fixture.value);
                source->fail = !stale;
                auto request = fixture.session->Load(fixture.Operation(2, SaveOperationKind::Load), source).Value();
                if (stale) {
                    auto next = fixture.generation;
                    ++next.scene;
                    RequireError(fixture.session->CommitAtSafePoint(RuntimePhase::CommitDeferredLifecycleChanges, next),
                                 SaveErrors::GenerationStale);
                    fixture.jobs.Shutdown(ShutdownPolicy::Cancel);
                } else
                    fixture.Finish(request);
                CHECK(request.Operation().Snapshot()->IsTerminal());
                CHECK(fixture.value->value == std::byte{0xfe});
                CHECK(fixture.value->published.empty());
                if (!stale)
                    CHECK(request.Operation().Snapshot()->terminalError->code.Value() == "game.restore.invalid_state");
            }
        }

        TEST_CASE("Runtime save foundation retirement pins worker inputs and settles without capturing its session", "[save][session]") {
            Fixture fixture;
            auto writer = std::make_shared<Writer>(fixture.store);
            writer->started = std::make_shared<std::promise<void>>();
            auto started = writer->started->get_future();
            std::promise<void> release;
            writer->release = release.get_future().share();
            auto request = fixture.session->Save(fixture.Operation(1, SaveOperationKind::Save), writer).Value();
            REQUIRE(fixture.Pump().HasValue());
            REQUIRE(started.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
            REQUIRE(fixture.session->Retire().HasValue());
            fixture.session.reset();
            release.set_value();
            fixture.jobs.Shutdown(ShutdownPolicy::Cancel);
            CHECK(request.Operation().Snapshot()->state == SaveOperationState::Cancelled);
            CHECK(writer->commits == 0);
        }

        TEST_CASE("Runtime save admission fences actual host clock reentry and resets after a clock failure", "[save][session]") {
            for (const bool clockFailure : {false, true}) {
                Fixture fixture;
                auto writer = std::make_shared<Writer>(fixture.store);
                int callbacks{};
                fixture.clock.onSample = [&] {
                    ++callbacks;
                    RequireError(fixture.session->Retire(), SaveErrors::LifecycleReentrant);
                    RequireError(fixture.session->Acknowledge(), SaveErrors::LifecycleReentrant);
                    RequireError(fixture.session->Save(fixture.Operation(9, SaveOperationKind::Save), writer),
                                 SaveErrors::LifecycleReentrant);
                    if (clockFailure)
                        throw std::runtime_error("injected host clock failure");
                };
                auto submitted = fixture.session->Save(fixture.Operation(1, SaveOperationKind::Save), writer);
                fixture.clock.onSample = {};
                REQUIRE(submitted.HasValue());
                auto request = std::move(submitted).Value();
                REQUIRE(request.Operation().IsValid());
                CHECK(callbacks == 1);
                if (clockFailure) {
                    REQUIRE(request.Operation().Snapshot()->state == SaveOperationState::Failed);
                    CHECK(request.Operation().Snapshot()->terminalError->code.Value() == SaveErrors::LifecycleCallbackFailed.code.Value());
                } else {
                    CHECK(fixture.barrier->Snapshot().Value().operation == request.Operation().Id());
                    CHECK(fixture.barrier->Snapshot().Value().state == SaveBarrierState::Pending);
                    fixture.Finish(request);
                    CHECK(request.Operation().Snapshot()->state == SaveOperationState::Completed);
                }
                REQUIRE(fixture.session->Acknowledge().HasValue());
                auto next = fixture.Save(2);
                fixture.Finish(next);
                CHECK(next.Operation().Snapshot()->state == SaveOperationState::Completed);
            }
        }

        TEST_CASE("Runtime save foundation null input and foreign admission use the same typed contract", "[save][session]") {
            Fixture fixture;
            auto source = std::make_shared<Source>(fixture.store, fixture.value);
            auto request = fixture.session->Load(fixture.Operation(1, SaveOperationKind::Load), source).Value();
            fixture.Finish(request);
            CHECK(request.Operation().Snapshot()->terminalError->code.Value() == SaveErrors::CompositionObjectMissing.code.Value());
            REQUIRE(fixture.session->Acknowledge().HasValue());
            std::optional<Error> error;
            std::thread foreign([&] {
                auto result = fixture.session->Load(fixture.Operation(2, SaveOperationKind::Load), source);
                if (result.HasError())
                    error = result.ErrorValue();
            });
            foreign.join();
            REQUIRE(error);
            CHECK(error->code.Value() == SaveErrors::ThreadAffinityViolation.code.Value());
        }
    }  // namespace
}  // namespace Horo::Runtime
