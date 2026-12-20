#include "Horo/Network/NetworkModeComposition.h"
#include "NetworkModeBindingTestSupport.h"
#include "NetworkTestUtils.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace Horo::Network {
    using TestSupport::Bytes;
    using TestSupport::Connection;
    using TestSupport::Id;
    using TestSupport::RequireError;
    using TestSupport::Session;
    using TestSupport::WireIdentity;

    namespace {
        struct Fixture final {
            NetworkTargetAssessment assessment{};
            NetworkTargetSelection selection{};

            explicit Fixture(const NetworkProjectRole role) {
                assessment.diagnostic.reason = NetworkTargetFailureReason::None;
                assessment.matrix.build = Id<NetworkProductBuildId>(10);
                assessment.matrix.productRevision = Id<NetworkProductCapabilityRevision>(11);
                assessment.matrix.hostRevision = Id<NetworkHostCapabilityRevision>(12);
                assessment.matrix.projectRevision = Id<NetworkProjectSettingsRevision>(13);
                assessment.matrix.roles[static_cast<std::size_t>(role)].selected = true;
                selection.role = role;
                selection.expectedBuild = assessment.matrix.build;
                selection.expectedProductRevision = assessment.matrix.productRevision;
                selection.expectedHostRevision = assessment.matrix.hostRevision;
                selection.expectedProjectRevision = assessment.matrix.projectRevision;
                if (role != NetworkProjectRole::Standalone) {
                    selection.provider = Id<NetworkTransportProviderId>(14);
                    selection.protocolVersion = {1, 0};
                }
            }

            [[nodiscard]] Result<NetworkModePlan> Plan(const std::span<const NetworkModeWorld> worlds,
                                                       const NetworkModePresentation presentation = {}) const {
                return ResolveNetworkModePlan(assessment, selection, 17, worlds, presentation);
            }
        };

        [[nodiscard]] NetworkModeWorld World(const NetworkModeWorldKind kind, const std::uint64_t scene) {
            return {kind, Runtime::SceneRuntimeId{scene}};
        }

        struct Calls final {
            std::shared_ptr<ModeBindingTests::BindingFixture> binding = std::make_shared<ModeBindingTests::BindingFixture>();
            std::vector<NetworkModeServiceRequest> created;
            std::vector<NetworkModeServiceRequest> prepared;
            std::vector<NetworkModeServiceRequest> activated;
            std::vector<NetworkModeServiceRequest> stopped;
            std::vector<Runtime::RuntimePhase> phases;
            std::function<void()> onCreate, onPrepare, onActivate, onCapture, onShutdown;
            std::size_t destroyed{};
            NetworkModeServiceKind failPrepare{NetworkModeServiceKind::Count};
            NetworkModeServiceKind failActivate{NetworkModeServiceKind::Count};
        };

        class Service final : public INetworkModeService {
        public:
            Service(std::shared_ptr<Calls> calls, NetworkModeServiceRequest request) : calls_(std::move(calls)), request_(request) {}

            ~Service() override {
                ++calls_->destroyed;
            }

            Result<void> Prepare() override {
                calls_->prepared.push_back(request_);
                if (calls_->onPrepare)
                    calls_->onPrepare();
                if (calls_->failPrepare == request_.service)
                    return Result<void>::Failure(MakeError(NetworkErrors::NetworkModeUnavailable, "Injected prepare failure."));
                return Result<void>::Success();
            }

            Result<void> Activate() override {
                calls_->activated.push_back(request_);
                if (calls_->onActivate)
                    calls_->onActivate();
                if (calls_->failActivate == request_.service)
                    return Result<void>::Failure(MakeError(NetworkErrors::NetworkModeUnavailable, "Injected activate failure."));
                return Result<void>::Success();
            }

            Result<NetworkAuthoredSceneProjection> CaptureAuthoredScene() const override {
                if (calls_->onCapture)
                    calls_->onCapture();
                return INetworkModeService::CaptureAuthoredScene();
            }

            Result<void> RunPhase(const Runtime::RuntimePhase phase) override {
                calls_->phases.push_back(phase);
                return Result<void>::Success();
            }

            Result<void> RunFixedTick(const Runtime::FixedStepContext &) override {
                calls_->phases.push_back(Runtime::RuntimePhase::FixedUpdate);
                return Result<void>::Success();
            }

            void Shutdown() noexcept override {
                calls_->stopped.push_back(request_);
                if (calls_->onShutdown)
                    calls_->onShutdown();
            }

        private:
            std::shared_ptr<Calls> calls_;
            NetworkModeServiceRequest request_;
        };

        [[nodiscard]] NetworkModeFactories Factories(const std::shared_ptr<Calls> &calls) {
            NetworkModeFactories factories;
            for (auto &factory : factories.services) {
                factory = [calls](const NetworkModeServiceRequest request) -> Result<std::unique_ptr<INetworkModeService>> {
                    calls->created.push_back(request);
                    if (calls->onCreate)
                        calls->onCreate();
                    return Result<std::unique_ptr<INetworkModeService>>::Success(std::make_unique<Service>(calls, request));
                };
            }
            return factories;
        }

        [[nodiscard]] std::size_t Count(const std::vector<NetworkModeServiceRequest> &requests, const NetworkModeServiceKind kind) {
            return static_cast<std::size_t>(std::count_if(requests.begin(), requests.end(), [kind](const auto &request) {
                return request.service == kind;
            }));
        }

        [[nodiscard]] std::shared_ptr<PeerSessionLifecycle> ActiveSession() {
            return ModeBindingTests::Active(Connection(), Session());
        }

        Result<NetworkModeComposition> Compose(NetworkModePlan plan, NetworkModeFactories factories, const std::shared_ptr<Calls> &calls) {
            auto composed =
                NetworkModeComposition::Create(plan, std::move(factories), NetworkWorldCompositionPurpose::Gameplay, calls->binding->setup);
            if (composed.HasError())
                return composed;
            auto mode = std::move(composed).Value();
            if (plan.mode != NetworkProjectRole::Standalone)
                calls->binding->Attach(mode);
            return Result<NetworkModeComposition>::Success(std::move(mode));
        }
    }  // namespace

    TEST_CASE("Network mode plan validates exact target evidence, world shape and presentation", "[unit][network][mode]") {
        const std::array standalone{World(NetworkModeWorldKind::Standalone, 1)};
        Fixture fixture(NetworkProjectRole::Standalone);
        REQUIRE(fixture.Plan(standalone).HasValue());
        RequireError(fixture.Plan({}), NetworkErrors::NetworkModeInvalid);
        fixture.assessment.diagnostic.reason = NetworkTargetFailureReason::NotPackaged;
        RequireError(fixture.Plan(standalone), NetworkErrors::NetworkModeInvalid);
        fixture.assessment.diagnostic.reason = NetworkTargetFailureReason::None;
        fixture.selection.expectedHostRevision = Id<NetworkHostCapabilityRevision>(99);
        RequireError(fixture.Plan(standalone), NetworkErrors::NetworkModeInvalid);

        const std::array listen{World(NetworkModeWorldKind::AuthorityServer, 2), World(NetworkModeWorldKind::Client, 4)};
        Fixture listenFixture(NetworkProjectRole::ListenServer);
        RequireError(listenFixture.Plan(listen), NetworkErrors::NetworkModeInvalid);
        REQUIRE(listenFixture.Plan(listen, {.localPlayer = true}).HasValue());
        const std::array duplicate{listen[0], World(NetworkModeWorldKind::Client, 2)};
        RequireError(listenFixture.Plan(duplicate, {.localPlayer = true}), NetworkErrors::NetworkModeInvalid);
        const std::array dedicated{World(NetworkModeWorldKind::AuthorityServer, 5)};
        RequireError(Fixture(NetworkProjectRole::DedicatedServer).Plan(dedicated, {.renderer = true}), NetworkErrors::NetworkModeInvalid);
    }

    TEST_CASE("Standalone omits network factories and dedicated omits presentation without changing Scene and Physics gameplay",
              "[unit][network][mode][headless]") {
        for (const auto mode : {NetworkProjectRole::Standalone, NetworkProjectRole::DedicatedServer}) {
            const std::array world{mode == NetworkProjectRole::Standalone ? World(NetworkModeWorldKind::Standalone, 1)
                                                                          : World(NetworkModeWorldKind::AuthorityServer, 2)};
            auto plan =
                Fixture(mode).Plan(world, mode == NetworkProjectRole::Standalone
                                              ? NetworkModePresentation{.audio = true, .renderer = true, .input = true, .localPlayer = true}
                                              : NetworkModePresentation{});
            REQUIRE(plan.HasValue());
            const auto calls = std::make_shared<Calls>();
            auto composed = Compose(plan.Value(), Factories(calls), calls);
            REQUIRE(composed.HasValue());
            auto host = std::move(composed).Value();
            REQUIRE(host.Start().HasValue());
            REQUIRE(host.ServicesStarted());
            CHECK(host.Active() == (mode == NetworkProjectRole::Standalone));
            CHECK(Count(calls->created, NetworkModeServiceKind::Scene) == 1);
            CHECK(Count(calls->created, NetworkModeServiceKind::Physics) == 1);
            CHECK(Count(calls->created, NetworkModeServiceKind::Transport) == (mode == NetworkProjectRole::Standalone ? 0 : 1));
            CHECK(Count(calls->created, NetworkModeServiceKind::Session) == (mode == NetworkProjectRole::Standalone ? 0 : 1));
            CHECK(Count(calls->created, NetworkModeServiceKind::Replication) == (mode == NetworkProjectRole::Standalone ? 0 : 1));
            if (mode == NetworkProjectRole::DedicatedServer) {
                for (const auto omitted : {NetworkModeServiceKind::Audio, NetworkModeServiceKind::Renderer, NetworkModeServiceKind::Gui,
                                           NetworkModeServiceKind::Input, NetworkModeServiceKind::LocalPlayer})
                    CHECK(Count(calls->created, omitted) == 0);
            }
            REQUIRE(host.RunPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges).HasValue());
            REQUIRE(host.Active());
            calls->phases.clear();
            CancellationSource cancellation;
            REQUIRE(host.RunFixedTick({1, Duration::FromNanoseconds(16'666'667), cancellation.Token()}).HasValue());
            CHECK(calls->phases.size() == calls->created.size());
            REQUIRE(host.Role(world[0].kind, world[0].scene).HasValue());
            host.Shutdown();
            host.Shutdown();
            CHECK(calls->stopped.size() == calls->created.size());
            RequireError(host.Role(world[0].kind, world[0].scene), NetworkErrors::NetworkModeUnavailable);
        }
    }

    TEST_CASE("Shutdown during dedicated startup retires each service after its callback returns", "[unit][network][mode][headless]") {
        const std::array worlds{World(NetworkModeWorldKind::AuthorityServer, 1)};
        const auto calls = std::make_shared<Calls>();
        auto host = Compose(Fixture(NetworkProjectRole::DedicatedServer).Plan(worlds).Value(), Factories(calls), calls).Value();
        const auto stop = [&] {
            host.Shutdown();
            CHECK(calls->stopped.empty());
            CHECK_FALSE(host.Active());
            CHECK_FALSE(host.ServicesStarted());
        };
        SECTION("factory") {
            calls->onCreate = stop;
        }
        SECTION("prepare") {
            calls->onPrepare = stop;
        }
        SECTION("activate") {
            calls->onActivate = stop;
        }
        SECTION("capture") {
            calls->onCapture = stop;
        }
        RequireError(host.Start(), NetworkErrors::NetworkModeShuttingDown);
        CHECK_FALSE(host.ServicesStarted());
        CHECK_FALSE(host.Active());
        CHECK(calls->created.size() == (calls->onCreate ? 1U : 5U));
        CHECK(calls->prepared.size() == (calls->onCreate ? 0U : calls->onPrepare ? 1U : 5U));
        CHECK(calls->activated.size() == (calls->onCapture ? 5U : calls->onActivate ? 1U : 0U));
        host.Shutdown();
        RequireError(host.Start(), NetworkErrors::NetworkModeShuttingDown);
        REQUIRE(calls->stopped.size() == calls->created.size());
        for (std::size_t i = 0; i < calls->created.size(); ++i)
            CHECK(calls->stopped[i].service == calls->created[calls->created.size() - i - 1].service);
    }

    TEST_CASE("Dedicated startup rejects a nested start without disturbing the outer transaction", "[unit][network][mode][headless]") {
        const std::array worlds{World(NetworkModeWorldKind::AuthorityServer, 1)};
        const auto calls = std::make_shared<Calls>();
        auto host = Compose(Fixture(NetworkProjectRole::DedicatedServer).Plan(worlds).Value(), Factories(calls), calls).Value();
        bool attempted = false;
        calls->onCreate = [&] {
            if (!attempted) {
                attempted = true;
                RequireError(host.Start(), NetworkErrors::NetworkModeInvalid);
            }
        };
        REQUIRE(host.Start().HasValue());
        REQUIRE(attempted);
        CHECK(host.ServicesStarted());
        CHECK(calls->created.size() == 5);
        CHECK(calls->stopped.empty());
    }

    TEST_CASE("Mode startup fails atomically and reverses every constructed participant", "[unit][network][mode][failure]") {
        const std::array worlds{World(NetworkModeWorldKind::AuthorityServer, 1), World(NetworkModeWorldKind::Client, 2)};
        auto plan = Fixture(NetworkProjectRole::ListenServer).Plan(worlds, {.localPlayer = true});
        REQUIRE(plan.HasValue());
        const auto calls = std::make_shared<Calls>();
        calls->failActivate = NetworkModeServiceKind::Physics;
        auto composed = Compose(plan.Value(), Factories(calls), calls);
        REQUIRE(composed.HasValue());
        auto host = std::move(composed).Value();
        RequireError(host.Start(), NetworkErrors::NetworkModeUnavailable);
        CHECK_FALSE(host.Active());
        CHECK(calls->stopped.size() == calls->created.size());
        RequireError(host.Role(NetworkModeWorldKind::AuthorityServer, worlds[0].scene), NetworkErrors::NetworkModeUnavailable);
    }

    TEST_CASE("Client admission, disconnect and listen travel fence session and Scene generations", "[unit][network][mode][lifecycle]") {
        const std::array worlds{World(NetworkModeWorldKind::AuthorityServer, 1), World(NetworkModeWorldKind::Client, 2)};
        auto plan = Fixture(NetworkProjectRole::ListenServer).Plan(worlds, {.localPlayer = true});
        REQUIRE(plan.HasValue());
        const auto calls = std::make_shared<Calls>();
        auto composed = Compose(plan.Value(), Factories(calls), calls);
        REQUIRE(composed.HasValue());
        auto host = std::move(composed).Value();
        REQUIRE(host.Start().HasValue());
        auto pending = PeerSessionLifecycle::Create(Connection(), Session(), {10, 20, 30, 100, 10});
        REQUIRE(pending.HasValue());
        RequireError(host.AdmitClientSession(NetworkModeWorldKind::Client,
                                             std::make_shared<PeerSessionLifecycle>(std::move(pending).Value()), Connection(), Session(),
                                             1),
                     NetworkErrors::GameplayDispatchRejected);
        REQUIRE(host.Role(NetworkModeWorldKind::Client, worlds[1].scene).HasError());
        auto active = ActiveSession();
        REQUIRE(host.AdmitClientSession(NetworkModeWorldKind::Client, active, Connection(), Session(), 22).HasValue());
        calls->binding->PublishInitial(host, active);
        CHECK(host.Role(NetworkModeWorldKind::Client, worlds[1].scene).Value().session == Session());
        CHECK(host.Role(NetworkModeWorldKind::AuthorityServer, worlds[0].scene).Value().authority.IsValid());
        const auto oldClientView = host.Role(NetworkModeWorldKind::Client, worlds[1].scene).Value();
        REQUIRE(host.ValidateRole(oldClientView).HasValue());

        const std::array next{World(NetworkModeWorldKind::AuthorityServer, 3), World(NetworkModeWorldKind::Client, 4)};
        RequireError(host.Travel(next, Runtime::RuntimePhase::FixedUpdate, Session()), NetworkErrors::NetworkModeInvalid);
        RequireError(host.Travel(next, Runtime::RuntimePhase::CommitDeferredLifecycleChanges, Session(9)), NetworkErrors::NetworkModeStale);
        REQUIRE(host.Travel(next, Runtime::RuntimePhase::CommitDeferredLifecycleChanges, Session()).HasValue());
        calls->binding->CommitTravel(host);
        RequireError(host.Role(NetworkModeWorldKind::Client, worlds[1].scene), NetworkErrors::NetworkModeStale);
        RequireError(host.Role(NetworkModeWorldKind::AuthorityServer, worlds[0].scene), NetworkErrors::NetworkModeStale);
        RequireError(host.ValidateRole(oldClientView), NetworkErrors::NetworkModeStale);
        CHECK(host.Role(NetworkModeWorldKind::AuthorityServer, next[0].scene).Value().authority.IsValid());
        CHECK(host.Role(NetworkModeWorldKind::Client, next[1].scene).Value().session == Session());
        const auto beforeDisconnect = host.Role(NetworkModeWorldKind::Client, next[1].scene).Value();
        RequireError(host.DisconnectClient(NetworkModeWorldKind::Client, Session(9)), NetworkErrors::NetworkModeStale);
        REQUIRE(host.DisconnectClient(NetworkModeWorldKind::Client, Session()).HasValue());
        CHECK(host.Role(NetworkModeWorldKind::Client, next[1].scene).HasError());
        // A copied generation is stale even though the disconnected world has no current role to dereference.
        RequireError(host.ValidateRole(beforeDisconnect), NetworkErrors::NetworkModeStale);
        RequireError(host.AdmitClientSession(NetworkModeWorldKind::Client, active, Connection(), Session(), 23),
                     NetworkErrors::NetworkModeStale);
        CHECK(host.Role(NetworkModeWorldKind::AuthorityServer, next[0].scene).Value().authority.IsValid());
        host.Shutdown();
        RequireError(host.Travel(next, Runtime::RuntimePhase::CommitDeferredLifecycleChanges), NetworkErrors::NetworkModeUnavailable);
    }

    TEST_CASE("Travel freezes the validated generation before invoking replacement factories", "[unit][network][mode][travel]") {
        constexpr auto kind = NetworkModeWorldKind::Standalone;
        const std::array original{World(kind, 1)};
        const auto replacement = World(kind, 2);
        std::array requested{replacement};
        const auto calls = std::make_shared<Calls>();
        auto host = Compose(Fixture(NetworkProjectRole::Standalone).Plan(original).Value(), Factories(calls), calls).Value();
        REQUIRE(host.Start().HasValue());
        calls->created.clear();
        calls->onCreate = [&] {
            requested = original;
        };
        REQUIRE(host.Travel(requested, Runtime::RuntimePhase::CommitDeferredLifecycleChanges).HasValue());
        REQUIRE(calls->created.size() == 2);
        CHECK(calls->created[0].scene == replacement.scene);
        CHECK(calls->created[1].scene == replacement.scene);
        CHECK(host.Role(kind, replacement.scene).HasValue());
        CHECK(host.Role(kind, original.front().scene).HasError());
    }

    TEST_CASE("A factory cannot publish a later travel generation inside an earlier replacement", "[unit][network][mode][travel]") {
        constexpr auto kind = NetworkModeWorldKind::Standalone;
        constexpr auto phase = Runtime::RuntimePhase::CommitDeferredLifecycleChanges;
        const std::array original{World(kind, 1)};
        const std::array requested{World(kind, 2)};
        const std::array later{World(kind, 3)};
        const auto calls = std::make_shared<Calls>();
        auto host = Compose(Fixture(NetworkProjectRole::Standalone).Plan(original).Value(), Factories(calls), calls).Value();
        REQUIRE(host.Start().HasValue());
        bool attempted{};
        calls->onCreate = [&] {
            if (std::exchange(attempted, true))
                return;
            CHECK(host.Travel(later, phase).HasError());
            CHECK(host.Role(kind, original.front().scene).HasValue());
        };
        REQUIRE(host.Travel(requested, phase).HasValue());
        REQUIRE(attempted);
        REQUIRE(host.Role(kind, requested.front().scene).HasValue());
        REQUIRE(host.Travel(later, phase).HasValue());
        CHECK(host.Role(kind, later.front().scene).HasValue());
    }

    TEST_CASE("Shutdown from a replacement callback retires detached travel services once", "[unit][network][mode][travel]") {
        constexpr auto kind = NetworkModeWorldKind::Standalone;
        const std::array original{World(kind, 1)};
        const std::array requested{World(kind, 2)};
        const auto calls = std::make_shared<Calls>();
        auto host = Compose(Fixture(NetworkProjectRole::Standalone).Plan(original).Value(), Factories(calls), calls).Value();
        REQUIRE(host.Start().HasValue());
        calls->created.clear();
        calls->prepared.clear();
        calls->activated.clear();
        const auto stop = [&] {
            host.Shutdown();
        };
        SECTION("factory") {
            calls->onCreate = stop;
        }
        SECTION("prepare") {
            calls->onPrepare = stop;
        }
        SECTION("activate") {
            calls->onActivate = stop;
        }
        RequireError(host.Travel(requested, Runtime::RuntimePhase::CommitDeferredLifecycleChanges), NetworkErrors::NetworkModeShuttingDown);
        CHECK_FALSE(host.ServicesStarted());
        CHECK_FALSE(host.TravelInProgress());
        CHECK(calls->created.size() == (calls->onCreate ? 1U : 2U));
        CHECK(calls->prepared.size() == (calls->onCreate ? 0U : calls->onPrepare ? 1U : 2U));
        CHECK(calls->activated.size() == (calls->onActivate ? 1U : 0U));
        host.Shutdown();
        for (const auto &candidate : calls->created) {
            CHECK(std::ranges::count_if(calls->stopped, [&](const auto &entry) {
                return entry.service == candidate.service && entry.scene == candidate.scene;
            }) == 1);
        }
    }

    TEST_CASE("A client retry cannot revive a cancelled remote travel occurrence", "[unit][network][mode][travel]") {
        constexpr auto client = NetworkModeWorldKind::Client;
        constexpr auto phase = Runtime::RuntimePhase::CommitDeferredLifecycleChanges;
        const std::array original{World(client, 1)};
        const auto calls = std::make_shared<Calls>();
        auto mode =
            Compose(Fixture(NetworkProjectRole::Client).Plan(original, {.localPlayer = true}).Value(), Factories(calls), calls).Value();
        REQUIRE(mode.Start().HasValue());
        const auto owner = calls->binding->binding.lock();
        REQUIRE(owner);
        InboundMessageContext context{Connection(), Session(), ActiveSession(), 22, {}};
        const auto &control = calls->binding->setup.policy.control;
        const NetworkWorldBindingRecord initial{NetworkWorldBindingKind::Initial,
                                                Id<NetworkSessionGeneration>(1),
                                                Id<ReplicationAuthorityEpoch>(1),
                                                42,
                                                {}};
        std::uint32_t sequence{};
        const auto deliver = [&](const NetworkWorldBindingRecord &record) {
            const auto payload = EncodeNetworkWorldBinding(record).Value();
            return owner->HandleAdmitted(context, {control.protocol,
                                                   control.id,
                                                   control.schema,
                                                   control.version,
                                                   MessageSequenceNumber{++sequence},
                                                   {},
                                                   {},
                                                   {payload.begin(), payload.end()}});
        };
        const auto admit = [&] {
            REQUIRE(mode.AdmitClientSession(client, context.session, context.connection, context.generation, context.ownerTick).HasValue());
            REQUIRE(deliver(initial).HasValue());
            REQUIRE(mode.RunPhase(phase).HasValue());
            REQUIRE(mode.Role(client, original.front().scene).HasValue());
        };
        CancellationSource registration;
        CancellationSource replacement;
        context.cancellation = registration.Token();
        admit();
        const std::array first{World(client, 2)};
        REQUIRE(mode.Travel(first, phase, context.generation).HasValue());
        const NetworkWorldBindingRecord cancelled{NetworkWorldBindingKind::PrepareTravel, Id<NetworkSessionGeneration>(3),
                                                  Id<ReplicationAuthorityEpoch>(3), 42, NetworkWorldBindingDigest(initial).Value()};
        REQUIRE(deliver(cancelled).HasValue());
        REQUIRE(deliver(cancelled).HasValue());
        enum class Interruption {
            Frame,
            BeforeCommit,
            AfterCommit,
            ForeignRegistration
        };
        const auto interruption =
            GENERATE(Interruption::Frame, Interruption::BeforeCommit, Interruption::AfterCommit, Interruption::ForeignRegistration);
        CAPTURE(interruption);
        CancellationSource frame;
        auto commit = cancelled;
        commit.kind = NetworkWorldBindingKind::CommitTravel;
        if (interruption == Interruption::ForeignRegistration) {
            context.cancellation = replacement.Token();
            RequireError(deliver(cancelled), NetworkErrors::NetworkModeStale);
            RequireError(deliver(commit), NetworkErrors::NetworkModeStale);
            CHECK_FALSE(owner->TravelReady());
            context.cancellation = registration.Token();
        }
        if (interruption == Interruption::AfterCommit || interruption == Interruption::ForeignRegistration) {
            REQUIRE(deliver(commit).HasValue());
            REQUIRE(owner->TravelReady());
        }
        if (interruption == Interruption::Frame)
            frame.RequestCancellation();
        else
            registration.RequestCancellation();
        REQUIRE(mode.RunPhase(phase, 1, frame.Token()).HasValue());
        const auto failure = mode.TakeTravelFailure();
        REQUIRE(failure.has_value());
        CHECK(failure->code.Value() == NetworkErrors::ReplicationWorldCancelled.code.Value());
        REQUIRE(mode.Role(client, original.front().scene).HasValue());
        CHECK(mode.Role(client, first.front().scene).HasError());
        context.cancellation = replacement.Token();

        const std::array retry{World(client, 3)};
        auto accepted = cancelled;
        SECTION("same admission") {
            REQUIRE(mode.Travel(retry, phase, context.generation).HasValue());
            RequireError(deliver(cancelled), NetworkErrors::NetworkModeStale);
            auto late = cancelled;
            late.kind = NetworkWorldBindingKind::CommitTravel;
            RequireError(deliver(late), NetworkErrors::NetworkModeStale);
            accepted.worldSession = Id<NetworkSessionGeneration>(4);
            RequireError(deliver(accepted), NetworkErrors::NetworkModeStale);
            accepted.remoteEpoch = Id<ReplicationAuthorityEpoch>(4);
        }
        SECTION("a new authenticated admission owns a separate generation sequence") {
            REQUIRE(mode.DisconnectClient(client, context.generation).HasValue());
            context.connection = Connection(4);
            context.generation = Session(9);
            context.session = ModeBindingTests::Active(context.connection, context.generation);
            sequence = 0;
            admit();
            REQUIRE(mode.Travel(retry, phase, context.generation).HasValue());
        }
        REQUIRE(deliver(accepted).HasValue());
        REQUIRE_FALSE(owner->TravelReady());
        accepted.kind = NetworkWorldBindingKind::CommitTravel;
        REQUIRE(deliver(accepted).HasValue());
        REQUIRE(mode.RunPhase(phase).HasValue());
        REQUIRE(mode.Role(client, retry.front().scene).Value().worldSession == accepted.worldSession);
        REQUIRE(mode.Role(client, original.front().scene).HasError());
    }

    TEST_CASE("Aggregate listen travel retains both old worlds after candidate failure", "[unit][network][mode][rollback]") {
        const std::array worlds{World(NetworkModeWorldKind::AuthorityServer, 21), World(NetworkModeWorldKind::Client, 22)};
        auto plan = Fixture(NetworkProjectRole::ListenServer).Plan(worlds, {.localPlayer = true});
        REQUIRE(plan.HasValue());
        const auto calls = std::make_shared<Calls>();
        auto composed = Compose(plan.Value(), Factories(calls), calls);
        REQUIRE(composed.HasValue());
        auto host = std::move(composed).Value();
        REQUIRE(host.Start().HasValue());
        auto active = ActiveSession();
        REQUIRE(host.AdmitClientSession(NetworkModeWorldKind::Client, active, Connection(), Session(), 22).HasValue());
        calls->binding->PublishInitial(host, active);
        calls->failPrepare = NetworkModeServiceKind::Physics;
        const std::array next{World(NetworkModeWorldKind::AuthorityServer, 23), World(NetworkModeWorldKind::Client, 24)};
        RequireError(host.Travel(next, Runtime::RuntimePhase::CommitDeferredLifecycleChanges, Session()),
                     NetworkErrors::NetworkModeUnavailable);
        CHECK(host.Role(NetworkModeWorldKind::AuthorityServer, worlds[0].scene).HasValue());
        CHECK(host.Role(NetworkModeWorldKind::Client, worlds[1].scene).Value().session == Session());
        RequireError(host.Role(NetworkModeWorldKind::AuthorityServer, next[0].scene), NetworkErrors::NetworkModeStale);
        calls->failPrepare = NetworkModeServiceKind::Count;
        REQUIRE(host.Travel(next, Runtime::RuntimePhase::CommitDeferredLifecycleChanges, Session()).HasValue());
        calls->binding->CommitTravel(host);
        host.Shutdown();
    }

    TEST_CASE("Canonical world ownership survives mode moves and revokes queued callbacks on shutdown",
              "[unit][network][mode][binding][move]") {
        const std::array worlds{World(NetworkModeWorldKind::AuthorityServer, 2), World(NetworkModeWorldKind::Client, 4)};
        const auto plan = Fixture(NetworkProjectRole::ListenServer).Plan(worlds, {.localPlayer = true});
        REQUIRE(plan.HasValue());
        auto calls = std::make_shared<Calls>();
        auto created = Compose(plan.Value(), Factories(calls), calls);
        REQUIRE(created.HasValue());
        auto beforeStart = std::move(created).Value();
        auto stable = NetworkModeHostAccess::Binding(beforeStart).lock();
        REQUIRE(stable);
        REQUIRE(beforeStart.Start().HasValue());
        auto client = ActiveSession();
        REQUIRE(beforeStart.AdmitClientSession(NetworkModeWorldKind::Client, client, Connection(), Session(), 22).HasValue());
        calls->binding->PublishInitial(beforeStart, client);
        auto afterStart = std::move(beforeStart);
        beforeStart.Shutdown();
        CHECK(NetworkModeHostAccess::Binding(afterStart).lock() == stable);
        const auto role = afterStart.Role(NetworkModeWorldKind::Client, worlds[1].scene);
        REQUIRE(role.HasValue());
        auto lease = afterStart.AcquireReplication(NetworkModeWorldKind::Client,
                                                   {worlds[1].scene, *role.Value().worldSession, Runtime::RuntimePhase::NetworkPoll, 0, {}},
                                                   ReplicationWorldCapability::ApplyAuthoritativeState);
        REQUIRE(lease.HasValue());
        calls->binding->transport.event = {.kind = NetworkTransportEventKind::PacketReceived,
                                           .connection = Connection(),
                                           .channel = {},
                                           .delivery = DeliveryPolicy::ReliableOrdered,
                                           .payload = std::vector<std::byte>(calls->binding->transport.sent.begin(),
                                                                             calls->binding->transport.sent.begin() +
                                                                                 calls->binding->transport.size)};
        calls->binding->transport.queued = true;
        afterStart.Shutdown();
        CHECK(lease.Value().IsRevoked());
        CHECK(afterStart.Role(NetworkModeWorldKind::Client, worlds[1].scene).HasError());
        const auto polled = calls->binding->dispatcher->RunNetworkPoll(22);
        REQUIRE(polled.HasValue());
        CHECK(polled.Value().rejectedPackets == 1);
        CHECK_FALSE(stable->Ready(NetworkModeWorldKind::Client, worlds[1].scene));
    }

    TEST_CASE("An authored inventory expires before client publication even when its final page arrived",
              "[unit][network][mode][binding][authored]") {
        constexpr auto phase = Runtime::RuntimePhase::CommitDeferredLifecycleChanges;
        constexpr auto replica = NetworkModeWorldKind::Client;
        const std::array worlds{World(NetworkModeWorldKind::AuthorityServer, 2), World(replica, 4)};
        auto setup = ModeBindingTests::Setup(128);
        setup.maximumPendingTicks = 2;
        setup.policy.authoredScene = NetworkAuthoredScenePolicy{{setup.policy.control.protocol,
                                                                 WireIdentity<MessageTypeId>(12),
                                                                 WireIdentity<MessageSchemaId>(13),
                                                                 {1, 0},
                                                                 false},
                                                                setup.policy.feature};
        auto calls = std::make_shared<Calls>();
        calls->binding = std::make_shared<ModeBindingTests::BindingFixture>(setup);
        const auto plan = Fixture(NetworkProjectRole::ListenServer).Plan(worlds, {.localPlayer = true});
        REQUIRE(plan.HasValue());
        auto created = Compose(plan.Value(), Factories(calls), calls);
        REQUIRE(created.HasValue());
        auto mode = std::move(created).Value();
        REQUIRE(mode.Start().HasValue());
        auto client = ActiveSession();
        REQUIRE(mode.AdmitClientSession(replica, client, Connection(), Session(), 22).HasValue());
        calls->binding->StageInitial(mode, client);
        calls->binding->Deliver();  // Complete empty inventory still waits for the structural commit.
        auto owner = calls->binding->binding.lock();
        REQUIRE(owner);
        const auto now = GENERATE(23u, 24u, 25u);
        REQUIRE(owner->Reconcile(now).HasValue());
        REQUIRE(mode.RunPhase(phase).HasValue());
        CHECK(mode.Role(replica, worlds[1].scene).HasValue() == (now == 23));
        CHECK(mode.Role(worlds[0].kind, worlds[0].scene).HasValue() == (now == 23));
    }

    TEST_CASE("Listen travel never reuses a live opposite-role Scene or retains cancelled services", "[unit][network][mode][travel]") {
        constexpr auto phase = Runtime::RuntimePhase::CommitDeferredLifecycleChanges;
        constexpr auto authority = NetworkModeWorldKind::AuthorityServer;
        constexpr auto replica = NetworkModeWorldKind::Client;
        const std::array worlds{World(authority, 2), World(replica, 4)};
        const auto calls = std::make_shared<Calls>();
        auto mode =
            Compose(Fixture(NetworkProjectRole::ListenServer).Plan(worlds, {.localPlayer = true}).Value(), Factories(calls), calls).Value();
        REQUIRE(mode.Start().HasValue());
        auto client = ActiveSession();
        REQUIRE(mode.AdmitClientSession(replica, client, Connection(), Session(), 22).HasValue());
        calls->binding->PublishInitial(mode, client);
        const auto initial = calls->created.size();
        enum class Scenario {
            ReusedScene,
            Cancelled,
            ShutdownFromCallback
        };
        const auto scenario = GENERATE(Scenario::ReusedScene, Scenario::Cancelled, Scenario::ShutdownFromCallback);
        CAPTURE(scenario);
        if (scenario == Scenario::ReusedScene) {
            const std::array conflict{World(authority, 4), World(replica, 5)};
            RequireError(mode.Travel(conflict, phase, Session()), NetworkErrors::NetworkModeInvalid);
            CHECK(calls->created.size() == initial);
            CHECK_FALSE(mode.TravelInProgress());
            return;
        }

        const bool stopFromCallback = scenario == Scenario::ShutdownFromCallback;
        const std::array next{World(authority, 3), World(replica, 5)};
        REQUIRE(mode.Travel(next, phase, Session()).HasValue());
        const auto candidates = calls->created.size() - initial;
        REQUIRE(candidates == 5);
        bool entered{};
        bool pending{};
        bool destroyedDuringCallback{};
        calls->onShutdown = [&] {
            if (std::exchange(entered, true))
                return;
            pending = mode.TravelInProgress();
            if (stopFromCallback) {
                mode.Shutdown();
                destroyedDuringCallback = calls->destroyed > initial;
            }
        };
        CancellationSource cancellation;
        cancellation.RequestCancellation();
        REQUIRE(mode.RunPhase(phase, 1, cancellation.Token()).HasValue());
        calls->onShutdown = {};
        REQUIRE(entered);
        CHECK_FALSE(pending);
        CHECK_FALSE(destroyedDuringCallback);
        CHECK_FALSE(mode.TravelInProgress());
        REQUIRE(mode.TakeTravelFailure().has_value());
        CHECK(mode.ServicesStarted() == !stopFromCallback);
        CHECK(calls->destroyed == (stopFromCallback ? calls->created.size() : candidates));
        std::size_t remaining = candidates;
        for (const auto &request : calls->stopped) {
            if (request.scene != next[0].scene && request.scene != next[1].scene)
                continue;
            REQUIRE(remaining > 0);
            const auto &expected = calls->created[initial + --remaining];
            CHECK(request.scene == expected.scene);
            CHECK(request.service == expected.service);
        }
        CHECK(remaining == 0);
        mode.Shutdown();
        CHECK(calls->stopped.size() == calls->created.size());
        CHECK(calls->destroyed == calls->created.size());
    }

    TEST_CASE("Listen travel rechecks cancellation and client lifetime before publishing a replacement",
              "[unit][network][mode][binding][travel]") {
        constexpr auto phase = Runtime::RuntimePhase::CommitDeferredLifecycleChanges;
        constexpr auto authority = NetworkModeWorldKind::AuthorityServer;
        constexpr auto replica = NetworkModeWorldKind::Client;
        const std::array worlds{World(authority, 2), World(replica, 4)};
        const auto plan = Fixture(NetworkProjectRole::ListenServer).Plan(worlds, {.localPlayer = true});
        REQUIRE(plan.HasValue());
        auto calls = std::make_shared<Calls>();
        auto created = Compose(plan.Value(), Factories(calls), calls);
        REQUIRE(created.HasValue());
        auto mode = std::move(created).Value();
        REQUIRE(mode.Start().HasValue());
        auto client = ActiveSession();
        REQUIRE(mode.AdmitClientSession(replica, client, Connection(), Session(), 22).HasValue());
        calls->binding->PublishInitial(mode, client);
        const auto oldAuthority = mode.Role(authority, worlds[0].scene).Value();
        const auto oldClient = mode.Role(replica, worlds[1].scene).Value();
        const std::array next{World(authority, 3), World(replica, 5)};
        REQUIRE(mode.Travel(next, phase, Session()).HasValue());
        auto owner = calls->binding->binding.lock();
        REQUIRE(owner);
        CancellationSource cancellation;
        const auto &transport = calls->binding->transport;
        std::uint64_t flushTick = 23;
        std::optional<MessageEnvelope> delayed;
        const auto *reason = &NetworkErrors::ReplicationWorldCancelled;
        SECTION("cancel while PREPARE is still in flight") {
            cancellation.RequestCancellation();
        }
        SECTION("cancel after a duplicate authenticated PREPARE") {
            calls->binding->Deliver();
            delayed = DecodeMessageEnvelope(std::span{transport.sent}.first(transport.size), *calls->binding->setup.codecs).Value();
            auto duplicate = *delayed;
            duplicate.sequence = duplicate.sequence.Next().Value();
            calls->binding->Dispatch(EncodeMessageEnvelope(duplicate, *calls->binding->setup.codecs).Value());
            cancellation.RequestCancellation();
        }
        SECTION("lost PREPARE expires before late delivery") {
            REQUIRE(owner->Flush(22).HasValue());
            delayed = DecodeMessageEnvelope(std::span{transport.sent}.first(transport.size), *calls->binding->setup.codecs).Value();
            flushTick = 22 + calls->binding->setup.maximumPendingTicks;
            REQUIRE(owner->Reconcile(flushTick).HasValue());
            reason = &NetworkErrors::SessionTimedOut;
        }
        SECTION("cancel during the transport query that reserves COMMIT") {
            calls->binding->Deliver();
            calls->binding->transport.cancelOnCapabilities = cancellation;
        }
        SECTION("a prior disconnect keeps its terminal reason despite frame cancellation") {
            REQUIRE(client->Shutdown(23));
            cancellation.RequestCancellation();
            reason = &NetworkErrors::SessionShuttingDown;
        }
        SECTION("client shutdown after authenticated PREPARE") {
            calls->binding->Deliver();
            REQUIRE(client->Shutdown(23));
            reason = &NetworkErrors::SessionShuttingDown;
        }
        REQUIRE(mode.RunPhase(phase, 1, cancellation.Token()).HasValue());
        REQUIRE_FALSE(mode.TravelInProgress());
        REQUIRE(mode.ValidateRole(oldAuthority).HasValue());
        REQUIRE(mode.Role(authority, next[0].scene).HasError());
        REQUIRE(mode.Role(replica, next[1].scene).HasError());
        CHECK(mode.ValidateRole(oldClient).HasValue() == (client->State() == PeerSessionState::Active));
        const auto failed = mode.TakeTravelFailure();
        REQUIRE(failed.has_value());
        CHECK(failed->code.Value() == reason->code.Value());
        calls->binding->transport.cancelOnCapabilities.reset();
        calls->binding->transport.size = 0;
        if (delayed)
            RequireError(owner->HandleAdmitted({Connection(), Session(), client, flushTick, {}}, *delayed),
                         NetworkErrors::NetworkModeStale);
        REQUIRE(owner->Flush(flushTick).HasValue());
        CHECK(calls->binding->transport.size == 0);
        mode.Shutdown();
        CHECK_FALSE(mode.TakeTravelFailure().has_value());
    }

    TEST_CASE("Published listen travel retains exact COMMIT debt through native backpressure", "[unit][network][mode][binding][travel]") {
        const std::array worlds{World(NetworkModeWorldKind::AuthorityServer, 2), World(NetworkModeWorldKind::Client, 4)};
        const auto plan = Fixture(NetworkProjectRole::ListenServer).Plan(worlds, {.localPlayer = true});
        REQUIRE(plan.HasValue());
        auto calls = std::make_shared<Calls>();
        auto created = Compose(plan.Value(), Factories(calls), calls);
        REQUIRE(created.HasValue());
        auto mode = std::move(created).Value();
        REQUIRE(mode.Start().HasValue());
        auto client = ActiveSession();
        REQUIRE(mode.AdmitClientSession(NetworkModeWorldKind::Client, client, Connection(), Session(), 22).HasValue());
        calls->binding->PublishInitial(mode, client);
        const auto oldClient = mode.Role(NetworkModeWorldKind::Client, worlds[1].scene);
        REQUIRE(oldClient.HasValue());
        const std::array next{World(NetworkModeWorldKind::AuthorityServer, 3), World(NetworkModeWorldKind::Client, 5)};
        REQUIRE(mode.Travel(next, Runtime::RuntimePhase::CommitDeferredLifecycleChanges, Session()).HasValue());
        calls->binding->Deliver();  // PREPARE is accepted and staged, but old roles still publish.
        CHECK(mode.ValidateRole(oldClient.Value()).HasValue());
        calls->binding->transport.backpressure = true;
        REQUIRE(mode.RunPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges).HasValue());
        REQUIRE(mode.Role(NetworkModeWorldKind::Client, next[1].scene).HasValue());
        CHECK(mode.ValidateRole(oldClient.Value()).HasError());
        auto owner = calls->binding->binding.lock();
        REQUIRE(owner);
        REQUIRE(owner->Flush(23).HasValue());
        REQUIRE(owner->CancelTravel().HasValue());  // Cannot discard a published COMMIT.
        REQUIRE(owner->Flush(24).HasValue());
        calls->binding->transport.backpressure = false;
        REQUIRE(owner->Flush(25).HasValue());
        const auto envelope = DecodeMessageEnvelope(std::span{calls->binding->transport.sent}.first(calls->binding->transport.size),
                                                    *calls->binding->setup.codecs);
        REQUIRE(envelope.HasValue());
        CHECK(envelope.Value().sequence.Value() == 3);
        const auto commit = DecodeNetworkWorldBinding(envelope.Value().payload);
        REQUIRE(commit.HasValue());
        CHECK(commit.Value().kind == NetworkWorldBindingKind::CommitTravel);
        CHECK(commit.Value().worldSession == *mode.Role(NetworkModeWorldKind::Client, next[1].scene).Value().worldSession);
    }

    TEST_CASE("Requested network gameplay cannot silently become transport qualification", "[unit][network][mode][binding][policy]") {
        for (const auto selected : {NetworkProjectRole::Client, NetworkProjectRole::ListenServer, NetworkProjectRole::DedicatedServer}) {
            std::array<NetworkModeWorld, 2> worlds{World(NetworkModeWorldKind::AuthorityServer, 1), World(NetworkModeWorldKind::Client, 2)};
            const auto count = selected == NetworkProjectRole::ListenServer ? 2u : 1u;
            if (selected == NetworkProjectRole::Client)
                worlds[0] = worlds[1];
            const auto plan =
                Fixture(selected).Plan(std::span{worlds}.first(count), {.localPlayer = selected != NetworkProjectRole::DedicatedServer});
            REQUIRE(plan.HasValue());
            auto calls = std::make_shared<Calls>();
            const auto missing = NetworkModeComposition::Create(plan.Value(), Factories(calls));
            RequireError(missing, NetworkErrors::AdmissionPolicyInvalid);
            CHECK(calls->created.empty());
            auto qualification =
                NetworkModeComposition::Create(plan.Value(), Factories(calls), NetworkWorldCompositionPurpose::TransportQualification);
            REQUIRE(qualification.HasValue());
            auto transportOnly = std::move(qualification).Value();
            REQUIRE(transportOnly.Start().HasValue());
            REQUIRE(transportOnly.ServicesStarted());
            CHECK(transportOnly.Role(worlds[0].kind, worlds[0].scene).HasError());
            CHECK(NetworkModeHostAccess::Binding(transportOnly).expired());
        }
    }
}  // namespace Horo::Network
