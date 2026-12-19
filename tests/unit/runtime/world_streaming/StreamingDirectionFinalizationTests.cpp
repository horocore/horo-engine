#include "StreamingFeatureBudgetTestSupport.h"

#include <functional>

namespace Horo::WorldStreaming::Detail {
    /** @brief Test-only inspection of the sole reservation and forward revision exhaustion. */
    class StreamingFeatureBudgetRevisionTestAccess final {
    public:
        static StreamingFeatureBudgetReservation OnlyReservation(const StreamingFeatureBudgetReservations &ledger) {
            REQUIRE(ledger.entries_.size() == 1);
            return ledger.entries_.front().reservation;
        }

        static void LeavePublications(StreamingFeatureBudgetReservations &ledger, const std::uint64_t remaining) {
            const auto next = std::numeric_limits<std::uint64_t>::max() - remaining;
            REQUIRE(next >= ledger.revision_.Value());
            ledger.revision_ = StreamingFeatureBudgetRevision::Create(next).Value();
        }
    };
}  // namespace Horo::WorldStreaming::Detail

namespace Horo::WorldStreaming {
    namespace {
        using namespace FeatureBudgetTestSupport;
        using Detail::StreamingFeatureBudgetRevisionTestAccess;
        using TestSupport::RequireError;
        using enum StreamingCellOperationTransition;

        struct Fixture final {
            Host host;
            StreamingFeatureBudgetReservations ledger{host.Ledger(1)};
            StreamingCellDirectionConfig config;
            DirectionTestSupport::ParticipantLog log;
            DirectionTestSupport::Participants participants;
            DirectionTestSupport::Participant *participant{};
            StreamingCellDirectionOwner owner;

            explicit Fixture(const StreamingCellOperationKind kind = StreamingCellOperationKind::Load)
                : config(DirectionTestSupport::Config(kind)), owner(Create()) {}

            StreamingCellDirectionOwner Create() {
                participant = &DirectionTestSupport::Add(participants, log, config, 1);
                return StreamingCellDirectionOwner::Create(ledger, config, Plan(Feature::Terrain, Amounts(12)),
                                                           config.operation.Handle().fence, participants)
                    .Value();
            }

            StreamingOwnerFrameBudget Frame() const {
                return StreamingOwnerFrameBudget::Create({ledger.Runtime().Scheduler().Owner(), IdentityFrom<StreamingOwnerWorkRevision>(1),
                                                          IdentityFrom<StreamingOwnerFrameId>(1), 10000, 1000})
                    .Value();
            }

            void Activating() {
                DirectionTestSupport::Forward(owner, BeginPreparation);
                DirectionTestSupport::Forward(owner, BeginActivation);
            }
        };

        class Receipt final : public IStreamingCellActivationReceipt {
        public:
            explicit Receipt(Fixture &fixture, std::function<void()> callback = {}) : fixture_(fixture), callback_(std::move(callback)) {}

            StreamingCellActivationRequirement Requirement() const noexcept override {
                return DirectionTestSupport::Requirement(1);
            }

            StreamingCellOperationHandle Operation() const noexcept override {
                return fixture_.owner.Operation().Handle();
            }

            std::uint64_t MaximumPublicationNanoseconds() const noexcept override {
                return 10;
            }

            void PublishPrepared() noexcept override {
                fixture_.log.published = true;
                if (callback_)
                    callback_();
            }

            void RollbackPrepared() noexcept override {
                fixture_.log.rolledBack = true;
            }

        private:
            Fixture &fixture_;
            std::function<void()> callback_;
        };

        StreamingCellActivationTransaction Prepare(Fixture &fixture, std::function<void()> callback = {}) {
            std::vector<std::unique_ptr<IStreamingCellActivationReceipt>> receipts;
            receipts.push_back(std::make_unique<Receipt>(fixture, std::move(callback)));
            const std::array required{DirectionTestSupport::Requirement(1)};
            return StreamingCellActivationTransaction::Prepare({IdentityFrom<StreamingCellActivationId>(1), fixture.owner.Operation(), 1,
                                                                StreamingCellActivationLifecycle::Active,
                                                                fixture.ledger.Runtime().Scheduler().Owner()},
                                                               required, std::move(receipts))
                .Value();
        }

        TEST_CASE("Aggregate completion waits for outstanding shared claims", "[unit][world_streaming][finalization]") {
            Fixture fixture;
            DirectionTestSupport::Forward(fixture.owner, BeginPreparation);
            auto &ledger = fixture.ledger;
            const auto reservation = StreamingFeatureBudgetRevisionTestAccess::OnlyReservation(ledger);
            const SharedAssetKey key{TestSupport::Asset(1), IdentityFrom<SharedAssetRevision>(1)};
            const auto claim = ledger.ClaimSharedPeak(ledger.Context(), reservation, Feature::Terrain, key, Amounts(8)).Value();
            const auto before = ledger.Context().revision;
            RequireError(fixture.owner.Advance(fixture.owner.Operation(), Complete),
                         WorldStreamingErrors::FeatureBudgetLifecycleUnavailable);
            CHECK(ledger.Context().revision == before);
            CHECK(ledger.Used(Axis::CpuResidentBytes).Value() == 12);
            REQUIRE(ledger.ReturnSharedPeak(ledger.Context(), claim).HasValue());
            REQUIRE(fixture.owner.Advance(fixture.owner.Operation(), Complete).HasValue());
            CHECK(ledger.Used(Axis::CpuResidentBytes).Value() == 0);
        }

        TEST_CASE("Aggregate activation rejects a rebound participant before publication", "[unit][world_streaming][finalization]") {
            Fixture fixture{StreamingCellOperationKind::Activate};
            fixture.Activating();
            auto transaction = Prepare(fixture);
            fixture.participant->rebound = DirectionTestSupport::Requirement(1, 2);
            auto frame = fixture.Frame();
            const auto before = fixture.ledger.Context().revision;
            RequireError(fixture.owner.CommitActivation(transaction, StreamingCellActivationCommitPoint::CommitDeferredLifecycleChanges,
                                                        frame, 0),
                         WorldStreamingErrors::CellDirectionStale);
            CHECK(fixture.log.rolledBack);
            CHECK_FALSE(fixture.log.published);
            CHECK(fixture.ledger.Context().revision == before);
            CHECK(fixture.ledger.Runtime().Scheduler().ReservedCount() == 1);
        }

        TEST_CASE("Aggregate finalization releases load at the last publication", "[unit][world_streaming][finalization]") {
            Fixture fixture;
            DirectionTestSupport::Forward(fixture.owner, BeginPreparation);
            StreamingFeatureBudgetRevisionTestAccess::LeavePublications(fixture.ledger, 1);
            const auto completed = fixture.owner.Advance(fixture.owner.Operation(), Complete);
            CHECK(completed.HasValue());
            CHECK(fixture.ledger.Context().revision.Value() == std::numeric_limits<std::uint64_t>::max());
            CHECK(fixture.ledger.Runtime().Scheduler().ReservedCount() == 0);
            CHECK(fixture.ledger.Runtime().Scheduler().ReservedCapacityUnits() == 0);
            CHECK(fixture.ledger.Used(Axis::CpuResidentBytes).Value() == 0);
            CHECK(fixture.owner.TakeTerminalResult().HasValue());
            CHECK(fixture.owner.TakeSucceededParticipants().HasValue());
            RequireError(fixture.ledger.BeginShutdown(fixture.ledger.Context()), WorldStreamingErrors::GenerationExhausted);
        }

        TEST_CASE("Provider callbacks cannot interrupt or drain their own retirement", "[unit][world_streaming][finalization]") {
            Fixture fixture;
            auto frame = fixture.Frame();
            const auto operation = fixture.owner.Operation().Handle();
            unsigned blocked{};
            fixture.participant->onRetirement = [&] {
                const auto nested = fixture.owner.Interrupt(operation, Replace);
                if (nested.HasError() && fixture.owner.PollRetirement(frame, 0).HasError())
                    ++blocked;
            };
            REQUIRE(fixture.owner.Interrupt(operation, Shutdown).HasValue());
            CHECK(blocked == 1);
            fixture.participant->failPoll = true;
            RequireError(fixture.owner.PollRetirement(frame, 0), WorldStreamingErrors::CellAssetRequestUnavailable);
            CHECK(blocked == 3);
            CHECK(fixture.log.leases == 1);
            fixture.participant->failPoll = false;
            fixture.participant->ready = true;
            REQUIRE(fixture.owner.PollRetirement(frame, 0).Value().Outcome() == StreamingCellOperationOutcome::Shutdown);
            CHECK(blocked == 4);
            CHECK(fixture.log.started.size() == 1);
            CHECK(fixture.log.leases == 0);
            CHECK(frame.ConsumedUnits() == 2);
            CHECK(fixture.ledger.Used(Axis::CpuResidentBytes).Value() == 0);
        }

        TEST_CASE("Shutdown retains every dependent lease across a failure at each retirement position",
                  "[unit][world_streaming][direction][shutdown]") {
            namespace Support = DirectionTestSupport;
            constexpr std::size_t count = 8;
            for (std::size_t fault = 0; fault < count; ++fault) {
                CAPTURE(fault);
                auto scheduler = Support::Scheduler();
                auto config = Support::Config(StreamingCellOperationKind::Activate);
                config.maximumParticipants = count;
                Support::ParticipantLog log;
                Support::Participants participants;
                Support::Participant *failing{};
                for (std::size_t index = 0; index < count; ++index) {
                    auto &provider = Support::Add(participants, log, config, count - index);
                    provider.ready = true;
                    if (index == fault)
                        failing = &provider;
                }
                REQUIRE(failing);
                failing->failPoll = true;
                auto owner = StreamingCellDirectionOwner::Create(scheduler, config, participants).Value();
                Support::Forward(owner, BeginPreparation);
                Support::Forward(owner, BeginActivation);
                auto frame = StreamingOwnerFrameBudget::Create({scheduler.Owner(), IdentityFrom<StreamingOwnerWorkRevision>(1),
                                                                IdentityFrom<StreamingOwnerFrameId>(1), 10000, 1000})
                                 .Value();
                scheduler.BeginShutdown();
                REQUIRE(owner.Interrupt(owner.Operation().Handle(), Shutdown).HasValue());
                for (std::size_t i = 0; i < fault; ++i)
                    REQUIRE(owner.PollRetirement(frame, 0).HasValue());
                RequireError(owner.PollRetirement(frame, 0), WorldStreamingErrors::CellAssetRequestUnavailable);
                CHECK(log.leases == count - fault);
                CHECK(scheduler.ReservedCount() == 1);
                failing->failPoll = false;
                for (std::size_t i = fault; i < count; ++i)
                    REQUIRE(owner.PollRetirement(frame, 0).HasValue());
                CHECK(owner.TakeTerminalResult().Value().Outcome() == StreamingCellOperationOutcome::Shutdown);
                CHECK(log.leases == 0);
                CHECK(log.started == log.revoked);
                CHECK(log.destroyed == log.started);
                CHECK(scheduler.State() == StreamingSchedulerAdmissionState::Closed);
            }
        }

        TEST_CASE("Aggregate finalization releases exact retirement at the last publication", "[unit][world_streaming][finalization]") {
            Fixture fixture;
            REQUIRE(fixture.owner.Interrupt(fixture.owner.Operation().Handle(), Cancel).HasValue());
            fixture.participant->ready = true;
            auto frame = fixture.Frame();
            StreamingFeatureBudgetRevisionTestAccess::LeavePublications(fixture.ledger, 1);
            const auto retired = fixture.owner.PollRetirement(frame, 0);
            CHECK(retired.HasValue());
            CHECK(fixture.ledger.Context().revision.Value() == std::numeric_limits<std::uint64_t>::max());
            CHECK(fixture.ledger.Runtime().Scheduler().ReservedCount() == 0);
            CHECK(fixture.ledger.Used(Axis::CpuResidentBytes).Value() == 0);
            CHECK(fixture.log.leases == 0);
            CHECK(fixture.owner.TakeTerminalResult().HasValue());
        }

        TEST_CASE("Aggregate activation rolls back before publication when exhausted", "[unit][world_streaming][finalization]") {
            Fixture fixture{StreamingCellOperationKind::Activate};
            fixture.Activating();
            auto transaction = Prepare(fixture);
            auto frame = fixture.Frame();
            StreamingFeatureBudgetRevisionTestAccess::LeavePublications(fixture.ledger, 0);
            RequireError(fixture.owner.CommitActivation(transaction, StreamingCellActivationCommitPoint::CommitDeferredLifecycleChanges,
                                                        frame, 0),
                         WorldStreamingErrors::GenerationExhausted);
            CHECK_FALSE(fixture.log.published);
            CHECK(fixture.log.rolledBack);
            CHECK(transaction.State() == StreamingCellActivationState::RolledBack);
            CHECK(fixture.owner.Operation().State() == StreamingCellOperationState::Activating);
            CHECK(fixture.ledger.Runtime().Scheduler().ReservedCount() == 1);
            CHECK(fixture.ledger.Used(Axis::CpuResidentBytes).Value() == 12);
            CHECK(fixture.ledger.Context().revision.Value() == std::numeric_limits<std::uint64_t>::max());
        }

        TEST_CASE("Aggregate activation finalization excludes callback reentry at last publication",
                  "[unit][world_streaming][finalization]") {
            Fixture fixture{StreamingCellOperationKind::Activate};
            fixture.Activating();
            bool shutdownRejected{}, interruptionRejected{};
            auto transaction = Prepare(fixture, [&] {
                shutdownRejected = fixture.ledger.BeginShutdown(fixture.ledger.Context()).HasError();
                interruptionRejected = fixture.owner.Interrupt(fixture.owner.Operation().Handle(), Cancel).HasError();
            });
            auto frame = fixture.Frame();
            StreamingFeatureBudgetRevisionTestAccess::LeavePublications(fixture.ledger, 1);
            CHECK(fixture.owner.CommitActivation(transaction, StreamingCellActivationCommitPoint::CommitDeferredLifecycleChanges, frame, 0)
                      .HasValue());
            CHECK(shutdownRejected);
            CHECK(interruptionRejected);
            CHECK(fixture.log.published);
            CHECK_FALSE(fixture.log.rolledBack);
            CHECK(fixture.ledger.Runtime().Scheduler().ReservedCount() == 0);
            CHECK(fixture.ledger.Used(Axis::CpuResidentBytes).Value() == 0);
            CHECK(fixture.ledger.Context().revision.Value() == std::numeric_limits<std::uint64_t>::max());
            CHECK(fixture.owner.TakeTerminalResult().HasValue());
            CHECK(fixture.owner.TakeSucceededParticipants().HasValue());
        }
    }  // namespace
}  // namespace Horo::WorldStreaming
