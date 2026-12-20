#include "Horo/WorldStreaming/StreamingFairQueue.h"
#include "Horo/WorldStreaming/StreamingFeatureBudgetReservations.h"
#include "StreamingFeatureBudgetTestSupport.h"
#include "StreamingPlannerFixture.h"
#include "WorldStreamingTestUtils.h"

#include <algorithm>
#include <chrono>
#include <limits>
#include <tuple>
#include <type_traits>
#include <utility>

namespace Horo::WorldStreaming {
    namespace {
        using TestSupport::IdentityFrom;
        using TestSupport::RequireError;
        using namespace WorldStreamingErrors;
        using namespace FeatureBudgetTestSupport;

        [[nodiscard]] StreamingCellOperation Operation(const std::uint64_t id = 1, const std::uint64_t generation = 1) {
            return StreamingCellOperation::Create({IdentityFrom<StreamingCellOperationId>(id),
                                                   {TestSupport::World(),
                                                    IdentityFrom<PartitionEpoch>(1),
                                                    {1, 2, 3, 0, TestSupport::Layer()},
                                                    IdentityFrom<StreamingGeneration>(generation)}},
                                                  StreamingCellOperationKind::Load)
                .Value();
        }

        [[nodiscard]] SharedAssetKey Key(const std::uint8_t id = 1) {
            return {TestSupport::Asset(id), IdentityFrom<SharedAssetRevision>(1)};
        }

        [[nodiscard]] Result<StreamingFeatureBudgetReservation> Admit(StreamingFeatureBudgetReservations &ledger,
                                                                      const StreamingFeatureBudgetPlan &plan = Plan(),
                                                                      const std::uint64_t id = 1, const std::uint64_t generation = 1,
                                                                      const std::uint64_t units = 1) {
            const auto operation = Operation(id, generation);
            return ledger.TryAdmit(ledger.Context(), operation, plan, units, operation.Handle().fence);
        }

        void Complete(StreamingFeatureBudgetReservations &ledger, const StreamingFeatureBudgetReservation &reservation) {
            REQUIRE(ledger.Advance(ledger.Context(), reservation, StreamingCellOperationTransition::BeginPreparation).HasValue());
            REQUIRE(ledger.Advance(ledger.Context(), reservation, StreamingCellOperationTransition::Complete).HasValue());
            REQUIRE(ledger.Release(ledger.Context(), reservation).HasValue());
        }

        [[nodiscard]] Result<SharedAssetLease> Realize(StreamingFeatureBudgetReservations &ledger,
                                                       const StreamingFeatureBudgetReservation &reservation,
                                                       const StreamingBudgetAmounts &cost = Amounts(12),
                                                       const StreamingBudgetAmounts &portion = Amounts(12),
                                                       const SharedAssetKey &key = Key(), const Feature feature = Feature::Terrain) {
            return ledger.RealizeShared(ledger.Context(), reservation,
                                        {feature, key, cost, portion, {reservation.scheduler.operation.fence, std::nullopt}});
        }

        void AcknowledgeOperationRetirement(StreamingFeatureBudgetReservations &ledger,
                                            const StreamingFeatureBudgetReservation &reservation) {
            REQUIRE(ledger.Advance(ledger.Context(), reservation, StreamingCellOperationTransition::AcknowledgeRetirement).HasValue());
            REQUIRE(ledger.Release(ledger.Context(), reservation).HasValue());
        }

        void RetireCache(StreamingFeatureBudgetReservations &ledger, const SharedAssetLease &lease) {
            REQUIRE(ledger.ReleaseShared(ledger.Context(), lease).HasValue());
            const auto retired = ledger.BeginRetireShared(ledger.Context(), lease.key, lease.charge).Value();
            REQUIRE(ledger.AcknowledgeSharedRetired(ledger.Context(), retired).HasValue());
        }

        struct ResidentFixture final {
            Host host;
            StreamingFeatureBudgetReservations ledger{host.Ledger()};
            StreamingFeatureBudgetReservation reservation;
            SharedAssetLease lease;

            explicit ResidentFixture(const std::uint64_t peak = 12)
                : reservation(Admit(ledger, Plan(Feature::Terrain, Amounts(peak))).Value()), lease(Realize(ledger, reservation).Value()) {}
        };

        static_assert(!std::is_copy_constructible_v<StreamingFeatureBudgetReservations>);
        static_assert(std::is_same_v<decltype(std::declval<StreamingFeatureBudgetReservations &>().Runtime()),
                                     const WorldStreamingRuntimeComposition &>);
        static_assert(std::is_same_v<decltype(std::declval<StreamingFeatureBudgetReservations &>().SharedAssets()),
                                     const SharedAssetResidencyLedger &>);

        TEST_CASE("Shared peak claims exclude direct transfers and preserve exact retry identity",
                  "[unit][world_streaming][feature_budget]") {
            Host host;
            auto ledger = host.Ledger();
            const auto operation = Admit(ledger, Plan(Feature::Terrain, Amounts(20))).Value();
            const auto first = ledger.ClaimSharedPeak(ledger.Context(), operation, Feature::Terrain, Key(), Amounts(12)).Value();
            const auto before = ledger.Context().revision;
            RequireError(Realize(ledger, operation), SharedAssetConflict);
            RequireError(Realize(ledger, operation, Amounts(12), Amounts(12), Key(2)), FeatureBudgetCapacityExceeded);
            RequireError(ledger.ClaimSharedPeak(ledger.Context(), operation, Feature::Terrain, Key(), Amounts(1)), SharedAssetConflict);
            RequireError(ledger.ClaimSharedPeak(ledger.Context(), operation, Feature::Terrain, Key(2), Amounts(0, 1)),
                         FeatureBudgetCapacityExceeded);
            auto altered = first;
            altered.cost = Amounts(1);
            RequireError(ledger.ReturnSharedPeak(ledger.Context(), altered), FeatureBudgetStale);
            RequireError(ledger.RealizeClaimedPeak(ledger.Context(), altered), FeatureBudgetStale);
            REQUIRE(ledger.Context().revision == before);
            REQUIRE(ledger.ReturnSharedPeak(ledger.Context(), first).HasValue());
            const auto retry = ledger.ClaimSharedPeak(ledger.Context(), operation, Feature::Terrain, Key(), Amounts(12)).Value();
            RequireError(ledger.ReturnSharedPeak(ledger.Context(), first), FeatureBudgetStale);
            RequireError(ledger.RealizeClaimedPeak(ledger.Context(), first), FeatureBudgetStale);
            const auto lease = ledger.RealizeClaimedPeak(ledger.Context(), retry).Value();
            RequireError(ledger.RealizeClaimedPeak(ledger.Context(), retry), FeatureBudgetStale);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 20);
            Complete(ledger, operation);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 12);
            RetireCache(ledger, lease);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 0);
        }

        TEST_CASE("Pending cache claims hold cancelled reservations until disposal during shutdown",
                  "[unit][world_streaming][feature_budget]") {
            Host host;
            auto ledger = host.Ledger(1, 1, 1);
            const auto operation = Admit(ledger, Plan(Feature::Foliage, Amounts(20))).Value();
            const auto claim = ledger.ClaimSharedPeak(ledger.Context(), operation, Feature::Foliage, Key(), Amounts(10)).Value();
            RequireError(ledger.ClaimSharedPeak(ledger.Context(), operation, Feature::Foliage, Key(2), Amounts(10)),
                         FeatureBudgetCapacityExceeded);
            REQUIRE(ledger.Advance(ledger.Context(), operation, StreamingCellOperationTransition::Cancel).HasValue());
            REQUIRE(ledger.Advance(ledger.Context(), operation, StreamingCellOperationTransition::AcknowledgeRetirement).HasValue());
            REQUIRE(ledger.BeginShutdown(ledger.Context()).HasValue());
            RequireError(ledger.RealizeClaimedPeak(ledger.Context(), claim), FeatureBudgetLifecycleUnavailable);
            RequireError(ledger.Release(ledger.Context(), operation), FeatureBudgetLifecycleUnavailable);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 20);
            REQUIRE(ledger.ReturnSharedPeak(ledger.Context(), claim).HasValue());
            REQUIRE(ledger.Release(ledger.Context(), operation).HasValue());
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 0);
            REQUIRE(ledger.State() == StreamingSchedulerAdmissionState::Closed);
        }

        TEST_CASE("Aggregate direction owns one admission and retains peaks through exact retirement",
                  "[unit][world_streaming][feature_budget][direction]") {
            Host host;
            auto ledger = host.Ledger(1);
            const auto config = DirectionTestSupport::Config();
            DirectionTestSupport::ParticipantLog log;
            DirectionTestSupport::Participants participants;
            auto &participant = DirectionTestSupport::Add(participants, log, config, 1);
            auto created = StreamingCellDirectionOwner::Create(ledger, config, Plan(Feature::Terrain, Amounts(12)),
                                                               config.operation.Handle().fence, participants);
            REQUIRE(created.HasValue());
            auto owner = std::move(created).Value();
            REQUIRE(participants.empty());
            REQUIRE(ledger.Runtime().Scheduler().ReservedCount() == 1);
            REQUIRE(ledger.Runtime().Scheduler().ReservedCapacityUnits() == config.capacityUnits);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 12);
            DirectionTestSupport::Forward(owner, StreamingCellOperationTransition::BeginPreparation);
            DirectionTestSupport::Demand(owner, StreamingDesiredResidency::Unloaded);
            auto frame =
                StreamingOwnerFrameBudget::Create({ledger.Runtime().Scheduler().Owner(), IdentityFrom<StreamingOwnerWorkRevision>(1),
                                                   IdentityFrom<StreamingOwnerFrameId>(1), 10000, 1000})
                    .Value();
            REQUIRE(owner.PollRetirement(frame, 0).Value().State() == StreamingCellOperationState::Retiring);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 12);
            REQUIRE(ledger.Runtime().Scheduler().ReservedCount() == 1);
            participant.ready = true;
            REQUIRE(owner.PollRetirement(frame, 0).Value().Outcome() == StreamingCellOperationOutcome::Cancelled);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 0);
            REQUIRE(ledger.Runtime().Scheduler().ReservedCount() == 0);
            REQUIRE(owner.TakeTerminalResult().HasValue());
            RequireError(owner.TakeTerminalResult(), CellDirectionLifecycleUnavailable);
            RequireError(owner.PollRetirement(frame, 0), CellDirectionLifecycleUnavailable);
        }

        TEST_CASE("Feature slices partition global capacity and general remainder without overflow",
                  "[unit][world_streaming][feature_budget]") {
            const auto policy = StreamingFeatureBudgetPolicy::Create(Aggregate(), Slices()).Value();
            REQUIRE(policy.Revision() == IdentityFrom<StreamingBudgetPolicyRevision>(3));
            for (const auto &amount : policy.GlobalCapacity().Entries()) {
                REQUIRE(amount.value == 100);
                for (std::size_t feature = 0; feature < StreamingBudgetFeatureCount; ++feature)
                    REQUIRE(policy.Capacity(static_cast<Feature>(feature)).Value().Value(amount.dimension).Value() == 20);
            }
            RequireError(policy.Capacity(Feature::Count), FeatureBudgetUnsupported);
            auto slices = Slices(25);
            const auto exact = StreamingFeatureBudgetPolicy::Create(Aggregate(), slices).Value();
            REQUIRE(exact.Capacity(Feature::General).Value().IsZero());
            slices[3].amounts = Amounts(26);
            RequireError(StreamingFeatureBudgetPolicy::Create(Aggregate(), slices), FeatureBudgetCapacityExceeded);
            slices = Slices(0);
            slices[0].amounts = Amounts(std::numeric_limits<std::uint64_t>::max());
            slices[1].amounts = Amounts(1);
            RequireError(StreamingFeatureBudgetPolicy::Create(Aggregate(std::numeric_limits<std::uint64_t>::max()), slices),
                         FeatureBudgetCapacityExceeded);
            slices[1].amounts = Amounts();
            REQUIRE(StreamingFeatureBudgetPolicy::Create(Aggregate(std::numeric_limits<std::uint64_t>::max()), slices).HasValue());
        }

        TEST_CASE("Feature policy and peak plans require complete unique supported feature vectors",
                  "[unit][world_streaming][feature_budget]") {
            auto slices = Slices();
            RequireError(StreamingFeatureBudgetPolicy::Create(Aggregate(), std::span{slices}.first(3)), FeatureBudgetInvalid);
            slices[3].feature = Feature::Terrain;
            RequireError(StreamingFeatureBudgetPolicy::Create(Aggregate(), slices), FeatureBudgetInvalid);
            slices[3].feature = Feature::General;
            RequireError(StreamingFeatureBudgetPolicy::Create(Aggregate(), slices), FeatureBudgetUnsupported);
            auto entries = PlanEntries(Feature::Physics, Amounts(1, 2, 3, 4, 5, 6, 7));
            std::ranges::reverse(entries);
            const auto plan = StreamingFeatureBudgetPlan::Create(entries).Value();
            REQUIRE(plan.Amounts(Feature::Physics).Value() == Amounts(1, 2, 3, 4, 5, 6, 7));
            RequireError(plan.Amounts(Feature::Count), FeatureBudgetUnsupported);
            RequireError(StreamingFeatureBudgetPlan::Create(std::span{entries}.first(4)), FeatureBudgetInvalid);
            entries[0].feature = Feature::Terrain;
            RequireError(StreamingFeatureBudgetPlan::Create(entries), FeatureBudgetInvalid);
            entries[0].feature = static_cast<Feature>(99);
            RequireError(StreamingFeatureBudgetPlan::Create(entries), FeatureBudgetUnsupported);
        }

        TEST_CASE("Feature reservation factory validates version host bindings and bounded metadata",
                  "[unit][world_streaming][feature_budget]") {
            Host host;
            const auto policy = StreamingFeatureBudgetPolicy::Create(Aggregate(), Slices()).Value();
            auto config = host.Config();
            config.contractVersion = 2;
            RequireError(StreamingFeatureBudgetReservations::Create(config, host.Bindings(), policy), FeatureBudgetUnsupported);
            config = host.Config();
            config.runtime.owner = {};
            RequireError(StreamingFeatureBudgetReservations::Create(config, host.Bindings(), policy), RuntimeCompositionInvalid);
            config = host.Config();
            config.sharedEntries = SharedAssetResidencyLimits::MaximumEntries + 1;
            RequireError(StreamingFeatureBudgetReservations::Create(config, host.Bindings(), policy), SharedAssetInvalid);
            config = host.Config();
            config.sharedLeases = 0;
            RequireError(StreamingFeatureBudgetReservations::Create(config, host.Bindings(), policy), SharedAssetInvalid);
            RequireError(StreamingFeatureBudgetReservations::Create(host.Config(), std::span<const StreamingRuntimeServiceBinding>{},
                                                                    policy),
                         RuntimeCompositionInvalid);
        }

        TEST_CASE("Atomic admission couples all resource axes and the actual canonical scheduler",
                  "[unit][world_streaming][feature_budget]") {
            Host host;
            auto ledger = host.Ledger();
            auto entries = PlanEntries();
            for (auto &entry : entries)
                entry.amounts = Amounts(20, 20, 20, 20, 20, 20, 20);
            const auto reservation = Admit(ledger, StreamingFeatureBudgetPlan::Create(entries).Value()).Value();
            REQUIRE(ledger.Runtime().Scheduler().Inspect(reservation.scheduler).Value().State() == StreamingCellOperationState::Admitted);
            REQUIRE(ledger.Runtime().Scheduler().ReservedCount() == 1);
            for (std::size_t axis = 0; axis < StreamingBudgetDimensionCount; ++axis)
                REQUIRE(ledger.Used(static_cast<Axis>(axis)).Value() == 100);
            const auto before = ledger.Context();
            RequireError(Admit(ledger, Plan(Feature::Physics, Amounts(1)), 2), FeatureBudgetCapacityExceeded);
            REQUIRE(ledger.Context().revision == before.revision);
            REQUIRE(ledger.Runtime().Scheduler().ReservedCount() == 1);
            Complete(ledger, reservation);
            for (std::size_t axis = 0; axis < StreamingBudgetDimensionCount; ++axis)
                REQUIRE(ledger.Used(static_cast<Axis>(axis)).Value() == 0);
        }

        TEST_CASE("Feature and scheduler denials leave both authorities unchanged", "[unit][world_streaming][feature_budget]") {
            Host host;
            auto ledger = host.Ledger(1);
            RequireError(Admit(ledger, Plan(Feature::Terrain, Amounts(21))), FeatureBudgetCapacityExceeded);
            const auto reservation = Admit(ledger, Plan(Feature::Terrain, Amounts(10)), 1, 1, 10).Value();
            const auto before = ledger.Context();
            RequireError(Admit(ledger, Plan(Feature::Physics, Amounts(1)), 2), SchedulerCapacityExceeded);
            REQUIRE(ledger.Context().revision == before.revision);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 10);
            Complete(ledger, reservation);
        }

        TEST_CASE("Owner policy revision and current generation fences reject stale admission atomically",
                  "[unit][world_streaming][feature_budget]") {
            Host host;
            auto ledger = host.Ledger();
            const auto operation = Operation();
            auto context = ledger.Context();
            context.owner.owner = IdentityFrom<StreamingRuntimeOwnerId>(999);
            RequireError(ledger.TryAdmit(context, operation, Plan(), 1, operation.Handle().fence), FeatureBudgetStale);
            context = ledger.Context();
            context.policyRevision = IdentityFrom<StreamingBudgetPolicyRevision>(4);
            RequireError(ledger.TryAdmit(context, operation, Plan(), 1, operation.Handle().fence), FeatureBudgetStale);
            context = ledger.Context();
            context.revision = {};
            RequireError(ledger.TryAdmit(context, operation, Plan(), 1, operation.Handle().fence), FeatureBudgetInvalid);
            RequireError(ledger.TryAdmit(ledger.Context(), operation, Plan(), 1, Operation(2, 2).Handle().fence), FeatureBudgetStale);
            RequireError(ledger.TryAdmit(ledger.Context(), operation, Plan(), 1, {}), FeatureBudgetInvalid);
            const auto old = ledger.Context();
            const auto reservation = Admit(ledger).Value();
            RequireError(ledger.Grow(old, reservation, Plan()), FeatureBudgetStale);
            REQUIRE(ledger.Runtime().Scheduler().ReservedCount() == 1);
            auto forged = reservation;
            ++forged.scheduler.capacityUnits;
            RequireError(ledger.Grow(ledger.Context(), forged, Plan()), FeatureBudgetStale);
            RequireError(ledger.Release(ledger.Context(), {}), FeatureBudgetInvalid);
            Complete(ledger, reservation);
        }

        TEST_CASE("Peak growth is checked before allocation and late-axis rejection is atomic", "[unit][world_streaming][feature_budget]") {
            Host host;
            auto ledger = host.Ledger();
            const auto reservation = Admit(ledger, Plan(Feature::Terrain, Amounts(10))).Value();
            REQUIRE(ledger.Grow(ledger.Context(), reservation, Plan(Feature::Terrain, Amounts(10))).HasValue());
            const auto before = ledger.Context();
            RequireError(ledger.Grow(ledger.Context(), reservation, Plan(Feature::Physics, Amounts(5, 0, 0, 0, 0, 0, 21))),
                         FeatureBudgetCapacityExceeded);
            REQUIRE(ledger.Used(Feature::Physics, Axis::CpuResidentBytes).Value() == 0);
            REQUIRE(ledger.Context().revision == before.revision);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 20);
            RequireError(ledger.Used(Feature::Count, Axis::CpuResidentBytes), FeatureBudgetUnsupported);
            RequireError(ledger.Used(Feature::Terrain, Axis::Count), BudgetDimensionUnsupported);
            RequireError(ledger.Used(Axis::Count), BudgetDimensionUnsupported);
            Complete(ledger, reservation);
        }

        TEST_CASE("Cache realization transfers a single charge and consumer release returns no premature credit",
                  "[unit][world_streaming][feature_budget]") {
            Host host;
            auto ledger = host.Ledger();
            const auto first = Admit(ledger, Plan(Feature::Terrain, Amounts(20))).Value();
            const auto lease = Realize(ledger, first).Value();
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 20);
            REQUIRE(ledger.SharedAssets().Charged(Axis::CpuResidentBytes).Value() == 12);
            const auto second = Admit(ledger, Plan(), 2, 2).Value();
            const auto reused = Realize(ledger, second, Amounts(12), Amounts(), Key(), Feature::Foliage).Value();
            REQUIRE(reused.charge == lease.charge);
            REQUIRE(ledger.SharedAssets().ChargedCount() == 1);
            REQUIRE(ledger.Used(Feature::Foliage, Axis::CpuResidentBytes).Value() == 0);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 20);
            Complete(ledger, first);
            Complete(ledger, second);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 12);
            REQUIRE(ledger.ReleaseShared(ledger.Context(), lease).HasValue());
            RequireError(ledger.BeginRetireShared(ledger.Context(), lease.key, lease.charge), SharedAssetLifecycleUnavailable);
            REQUIRE(ledger.ReleaseShared(ledger.Context(), reused).HasValue());
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 12);
            const auto retirement = ledger.BeginRetireShared(ledger.Context(), lease.key, lease.charge).Value();
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 12);
            REQUIRE(ledger.AcknowledgeSharedRetired(ledger.Context(), retirement).HasValue());
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 0);
        }

        TEST_CASE("Cache reuse resolves explicitly reserved duplicate peaks without additive physical accounting",
                  "[unit][world_streaming][feature_budget]") {
            Host host;
            auto ledger = host.Ledger();
            const auto first = Admit(ledger, Plan(Feature::Terrain, Amounts(12))).Value();
            const auto lease = Realize(ledger, first).Value();
            const auto second = Admit(ledger, Plan(Feature::Foliage, Amounts(12)), 2, 2).Value();
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 24);
            const auto unchanged = ledger.Context();
            RequireError(Realize(ledger, second, Amounts(13), Amounts(), Key(), Feature::Foliage), SharedAssetConflict);
            REQUIRE(ledger.Context().revision == unchanged.revision);
            const SharedAssetRetirement premature{ledger.Context().owner.owner, lease.charge, lease.key};
            RequireError(ledger.AcknowledgeSharedRetired(ledger.Context(), premature), SharedAssetLifecycleUnavailable);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 24);
            const auto reused = Realize(ledger, second, Amounts(12), Amounts(12), Key(), Feature::Foliage).Value();
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 12);
            REQUIRE(ledger.Used(Feature::Foliage, Axis::CpuResidentBytes).Value() == 0);
            RequireError(Realize(ledger, second, Amounts(12), Amounts(), Key(), Feature::Foliage), SharedAssetConflict);
            Complete(ledger, first);
            Complete(ledger, second);
            REQUIRE(ledger.ReleaseShared(ledger.Context(), reused).HasValue());
            RetireCache(ledger, lease);
        }

        TEST_CASE("Materialization validates costs exact consumers and child lease capacity before mutation",
                  "[unit][world_streaming][feature_budget]") {
            Host host;
            auto ledger = host.Ledger(4, 1, 1);
            const auto reservation = Admit(ledger, Plan(Feature::Terrain, Amounts(20))).Value();
            const auto before = ledger.Context();
            RequireError(Realize(ledger, reservation, Amounts(12), Amounts(11)), FeatureBudgetInvalid);
            RequireError(Realize(ledger, reservation, Amounts(21), Amounts(21)), FeatureBudgetCapacityExceeded);
            RequireError(Realize(ledger, reservation, Amounts(12), Amounts(12), {}, Feature::Terrain), SharedAssetInvalid);
            RequireError(Realize(ledger, reservation, Amounts(12), Amounts(12), Key(), Feature::Count), FeatureBudgetUnsupported);
            RequireError(ledger.RealizeShared(ledger.Context(), reservation,
                                              {Feature::Terrain,
                                               Key(),
                                               Amounts(12),
                                               Amounts(12),
                                               {Operation(2, 2).Handle().fence, std::nullopt}}),
                         FeatureBudgetStale);
            REQUIRE(ledger.Context().revision == before.revision);
            const auto lease = Realize(ledger, reservation).Value();
            const auto second = Admit(ledger, Plan(Feature::Physics, Amounts(5)), 2, 2).Value();
            const auto retained = ledger.Context();
            RequireError(Realize(ledger, second, Amounts(12), Amounts(), Key(), Feature::Physics), SharedAssetCapacityExceeded);
            REQUIRE(ledger.Context().revision == retained.revision);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 25);
            Complete(ledger, reservation);
            Complete(ledger, second);
            RetireCache(ledger, lease);
        }

        TEST_CASE("Cancellation failure and replacement retain peak and cache charges until exact retirement",
                  "[unit][world_streaming][feature_budget]") {
            for (const auto reason : {StreamingCellOperationTransition::Cancel, StreamingCellOperationTransition::Fail,
                                      StreamingCellOperationTransition::Replace}) {
                Host host;
                auto ledger = host.Ledger();
                const auto reservation = Admit(ledger, Plan(Feature::Terrain, Amounts(20))).Value();
                const auto lease = Realize(ledger, reservation).Value();
                REQUIRE(ledger.Advance(ledger.Context(), reservation, reason).Value().State() == StreamingCellOperationState::Retiring);
                RequireError(ledger.Release(ledger.Context(), reservation), SchedulerLifecycleUnavailable);
                RequireError(ledger.Grow(ledger.Context(), reservation, Plan()), FeatureBudgetLifecycleUnavailable);
                RequireError(Realize(ledger, reservation), FeatureBudgetLifecycleUnavailable);
                REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 20);
                const auto successor = Admit(ledger, Plan(Feature::Physics, Amounts(10)), 2, 2).Value();
                AcknowledgeOperationRetirement(ledger, reservation);
                REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 22);
                Complete(ledger, successor);
                RetireCache(ledger, lease);
                REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 0);
            }
        }

        TEST_CASE("Late cache retirement cannot free a successor charge or a new owner", "[unit][world_streaming][feature_budget]") {
            ResidentFixture fixture{12};
            auto &ledger = fixture.ledger;
            const auto &first = fixture.reservation;
            const auto &lease = fixture.lease;
            Complete(ledger, first);
            REQUIRE(ledger.ReleaseShared(ledger.Context(), lease).HasValue());
            const auto old = ledger.BeginRetireShared(ledger.Context(), lease.key, lease.charge).Value();
            REQUIRE(ledger.AcknowledgeSharedRetired(ledger.Context(), old).HasValue());
            const auto second = Admit(ledger, Plan(Feature::Terrain, Amounts(12)), 2, 2).Value();
            const auto newer = Realize(ledger, second).Value();
            REQUIRE(newer.charge != old.charge);
            const auto before = ledger.Context();
            RequireError(ledger.AcknowledgeSharedRetired(ledger.Context(), old), FeatureBudgetStale);
            REQUIRE(ledger.Context().revision == before.revision);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 12);
            auto foreign = newer;
            foreign.owner = IdentityFrom<StreamingRuntimeOwnerId>(99);
            RequireError(ledger.ReleaseShared(ledger.Context(), foreign), SharedAssetStale);
            Complete(ledger, second);
            RetireCache(ledger, newer);
        }

        TEST_CASE("Source and layer replay preserves the cell package load and cache retirement across registration order",
                  "[unit][world_streaming][feature_budget][asset-replay]") {
            const auto partition = PlannerFixture::Partition(2);
            const auto owner = partition.Binding().owner;
            const auto replay = [&](const StreamingSourceRequest &first, const StreamingSourceRequest &second) {
                auto planner = PlannerFixture::Planner(partition);
                auto a = planner->Register(first).Value();
                auto b = planner->Register(second).Value();
                const auto plan = PlannerFixture::Finish(*planner, 1000);
                REQUIRE(plan.contributions.size() == 2);
                REQUIRE(plan.cells.size() == 1);
                const auto sampledAt = plan.sampledAtServiceMilliseconds;
                const auto demand = plan.cells.front();
                REQUIRE(demand.residency == StreamingDesiredResidency::Loaded);
                REQUIRE(demand.pinnedFloor == StreamingDesiredResidency::Loaded);
                REQUIRE(demand.prioritySource);
                const auto chunk = partition.Resolve(demand.cell).Value()->package.chunkAsset;
                const SharedAssetKey key{chunk, IdentityFrom<SharedAssetRevision>(1)};

                Host host;
                auto config = host.Config(1, 1, 1);
                config.runtime.owner = owner;
                auto ledger =
                    StreamingFeatureBudgetReservations::Create(config, host.Bindings(),
                                                               StreamingFeatureBudgetPolicy::Create(Aggregate(), Slices()).Value())
                        .Value();
                const StreamingFence fence{owner.partition, owner.epoch, demand.cell.cell, IdentityFrom<StreamingGeneration>(1)};
                const auto load =
                    StreamingCellOperation::Create({IdentityFrom<StreamingCellOperationId>(1), fence}, StreamingCellOperationKind::Load)
                        .Value();
                const auto peak = Plan(Feature::General, Amounts(12));
                const auto reservation = ledger.TryAdmit(ledger.Context(), load, peak, 1, fence).Value();
                const auto lease = Realize(ledger, reservation, Amounts(12), Amounts(12), key, Feature::General).Value();
                Complete(ledger, reservation);
                CHECK(ledger.Runtime().Scheduler().ReservedCount() == 0);
                CHECK(ledger.Used(Axis::CpuResidentBytes).Value() == 12);

                auto disabled = PlannerFixture::Environment(2);
                disabled.enabledLayers = {};
                REQUIRE(planner->ReplaceEnvironment(disabled).HasValue());
                RequireError(planner->ReplaceEnvironment(PlannerFixture::Environment(1)), SourceRevisionStale);
                const auto withdrawn = PlannerFixture::Finish(*planner, 1010);
                REQUIRE(withdrawn.cells.empty());
                REQUIRE(withdrawn.contributions.empty());
                REQUIRE(ledger.ReleaseShared(ledger.Context(), lease).HasValue());
                const auto retirement = ledger.BeginRetireShared(ledger.Context(), key, lease.charge).Value();
                CHECK(ledger.Used(Axis::CpuResidentBytes).Value() == 12);
                REQUIRE(ledger.AcknowledgeSharedRetired(ledger.Context(), retirement).HasValue());
                CHECK(ledger.Used(Axis::CpuResidentBytes).Value() == 0);
                return std::tuple{sampledAt, demand.residency, demand.pinnedFloor, demand.prioritySource->id, reservation.scheduler,
                                  retirement};
            };
            const auto camera = PlannerFixture::Source(1, StreamingSourceIntent::Camera, 0, 99);
            auto preload = PlannerFixture::Source(2, StreamingSourceIntent::Preload, 0, 99);
            preload.retention = StreamingRetention::Pinned;
            const auto forward = replay(camera, preload);
            const auto reversed = replay(preload, camera);
            CHECK(reversed == forward);
        }

        TEST_CASE("Borrowed provider replacement waits for both canonical operations and cache ownership",
                  "[unit][world_streaming][feature_budget]") {
            ResidentFixture fixture{12};
            auto &ledger = fixture.ledger;
            const auto &reservation = fixture.reservation;
            const auto &lease = fixture.lease;
            RequireError(ledger.ReplaceServices(ledger.Context(), IdentityFrom<StreamingRuntimeCompositionRevision>(2),
                                                fixture.host.Bindings()),
                         FeatureBudgetLifecycleUnavailable);
            Complete(ledger, reservation);
            RequireError(ledger.ReplaceServices(ledger.Context(), IdentityFrom<StreamingRuntimeCompositionRevision>(2),
                                                fixture.host.Bindings()),
                         FeatureBudgetLifecycleUnavailable);
            RetireCache(ledger, lease);
            const auto before = ledger.Context();
            RequireError(ledger.ReplaceServices(ledger.Context(), IdentityFrom<StreamingRuntimeCompositionRevision>(1),
                                                fixture.host.Bindings()),
                         RuntimeCompositionRevisionStale);
            REQUIRE(ledger.Context().revision == before.revision);
            REQUIRE(ledger.ReplaceServices(ledger.Context(), IdentityFrom<StreamingRuntimeCompositionRevision>(2), fixture.host.Bindings())
                        .HasValue());
            REQUIRE(ledger.Runtime().Revision() == IdentityFrom<StreamingRuntimeCompositionRevision>(2));
        }

        TEST_CASE("Scheduler pressure preserves fair admission and exact resource retirement through shutdown",
                  "[unit][world_streaming][scheduler][qualification]") {
            using Transition = StreamingCellOperationTransition;
            using enum StreamingFairQueueEligibility;
            Host host;
            auto ledger = host.Ledger(1);
            const auto residentCost = Amounts(12, 5);
            const auto pendingPlan = Plan(Feature::Foliage, residentCost);
            const auto initial = Admit(ledger, Plan(Feature::Terrain, Amounts(20, 8, 4, 2))).Value();
            const auto initialLease = Realize(ledger, initial, residentCost, residentCost).Value();

            const auto queueId = IdentityFrom<StreamingFairQueueId>(41);
            const auto priority = StreamingPriorityPolicy::Create({.id = IdentityFrom<StreamingPriorityPolicyId>(1),
                                                                   .revision = IdentityFrom<StreamingPriorityPolicyRevision>(1),
                                                                   .maximumCandidates = 2});
            REQUIRE(priority.HasValue());
            auto created = StreamingFairQueue::Create({.id = queueId,
                                                       .partition = ledger.Context().owner.partition,
                                                       .epoch = ledger.Context().owner.epoch,
                                                       .maximumEntries = 2,
                                                       .maximumPriorityDispatches = 1},
                                                      priority.Value());
            REQUIRE(created.HasValue());
            auto queue = std::move(created).Value();
            std::uint64_t now{};
            const auto context = [&] {
                return StreamingFairQueueContext{queueId, queue.Revision(), now};
            };

            const auto queueEntry = [&](const std::uint64_t id, const float score) {
                auto fence = initial.scheduler.operation.fence;
                fence.cell.x = static_cast<std::int32_t>(id);
                return StreamingFairQueueEntry{.operation = {IdentityFrom<StreamingCellOperationId>(id), fence},
                                               .priority = {.source = {.id = IdentityFrom<StreamingSourceId>(id),
                                                                       .owner = TestSupport::Owner(),
                                                                       .intent = StreamingSourceIntent::Camera,
                                                                       .priority = StreamingSourcePriority::Create(score).Value(),
                                                                       .revision = IdentityFrom<StreamingSourceRevision>(1)},
                                                            .cell = fence.cell}};
            };
            const auto reserve = [&](const StreamingCellOperationHandle &handle, const StreamingFeatureBudgetPlan &plan) {
                const auto operation = StreamingCellOperation::Create(handle, StreamingCellOperationKind::Load);
                REQUIRE(operation.HasValue());
                return ledger.TryAdmit(ledger.Context(), operation.Value(), plan, 1, handle.fence);
            };
            const auto older = queueEntry(2, 0.0F);
            const auto urgent = queueEntry(3, 1'000.0F);
            const auto arrival = queueEntry(4, 1'000.0F);
            REQUIRE(queue.Enqueue(context(), older).HasValue());
            ++now;
            REQUIRE(queue.Enqueue(context(), urgent).HasValue());
            const auto fullQueue = queue.Revision();
            const auto fullLedger = ledger.Context().revision;
            RequireError(queue.Enqueue(context(), arrival), FairQueueCapacityExceeded);
            RequireError(reserve(urgent.operation, pendingPlan), SchedulerCapacityExceeded);
            CHECK(queue.Revision() == fullQueue);
            CHECK(ledger.Context().revision == fullLedger);
            CHECK(ledger.Used(Axis::CpuResidentBytes).Value() == 20);
            CHECK(ledger.Used(Axis::StagingBytes).Value() == 4);
            const std::array blocked{StreamingFairQueueAdmission{older.operation, Deferred},
                                     StreamingFairQueueAdmission{urgent.operation, Deferred}};
            const auto deferred = queue.Select(context(), blocked);
            REQUIRE(deferred.HasValue());
            CHECK_FALSE(deferred.Value());
            CHECK(queue.Size() == 2);

            Complete(ledger, initial);
            CHECK(ledger.Used(Axis::CpuResidentBytes).Value() == 12);
            const std::array eligible{StreamingFairQueueAdmission{older.operation, Admissible},
                                      StreamingFairQueueAdmission{urgent.operation, Admissible}};
            const auto firstChoice = queue.Select(context(), eligible).Value();
            REQUIRE(firstChoice);
            CHECK(firstChoice->operation == urgent.operation);
            CHECK(firstChoice->reason == StreamingFairQueueDispatchReason::Priority);
            const auto admitted = reserve(firstChoice->operation, pendingPlan);
            REQUIRE(admitted.HasValue());
            REQUIRE(queue.CommitDispatch(context(), *firstChoice).HasValue());
            const auto urgentReservation = admitted.Value();
            const auto urgentLease = Realize(ledger, urgentReservation, residentCost, residentCost, Key(), Feature::Foliage).Value();
            CHECK(urgentLease.charge == initialLease.charge);
            CHECK(ledger.SharedAssets().ChargedCount() == 1);
            CHECK(ledger.SharedAssets().LeaseCount() == 2);
            CHECK(ledger.Used(Axis::CpuResidentBytes).Value() == 12);
            CHECK(ledger.Used(Axis::GpuResidentBytes).Value() == 5);

            REQUIRE(ledger.Advance(ledger.Context(), urgentReservation, Transition::BeginPreparation).HasValue());
            const auto workerContext = ledger.Context();
            REQUIRE(ledger.Advance(workerContext, urgentReservation, Transition::Cancel).HasValue());
            const auto cancelled = ledger.Context().revision;
            RequireError(ledger.Advance(workerContext, urgentReservation, Transition::Complete), FeatureBudgetStale);
            RequireError(ledger.Advance(ledger.Context(), urgentReservation, Transition::Fail), CellOperationTransitionInvalid);
            RequireError(ledger.Release(ledger.Context(), urgentReservation), SchedulerLifecycleUnavailable);
            CHECK(ledger.Context().revision == cancelled);
            const auto cancelledResult = ledger.Advance(ledger.Context(), urgentReservation, Transition::AcknowledgeRetirement);
            REQUIRE(cancelledResult.HasValue());
            CHECK(cancelledResult.Value().Outcome() == StreamingCellOperationOutcome::Cancelled);
            RequireError(ledger.Advance(ledger.Context(), urgentReservation, Transition::AcknowledgeRetirement),
                         CellOperationTransitionInvalid);
            REQUIRE(ledger.Release(ledger.Context(), urgentReservation).HasValue());

            ++now;
            REQUIRE(queue.Enqueue(context(), arrival).HasValue());
            const std::array competing{StreamingFairQueueAdmission{arrival.operation, Admissible},
                                       StreamingFairQueueAdmission{older.operation, Admissible}};
            const auto secondChoice = queue.Select(context(), competing).Value();
            REQUIRE(secondChoice);
            CHECK(secondChoice->operation == older.operation);
            CHECK(secondChoice->reason == StreamingFairQueueDispatchReason::OldestAdmissible);
            const auto retained = reserve(secondChoice->operation, pendingPlan);
            REQUIRE(retained.HasValue());
            REQUIRE(queue.CommitDispatch(context(), *secondChoice).HasValue());
            CHECK(queue.Size() == 1);
            REQUIRE(ledger.Advance(ledger.Context(), retained.Value(), Transition::BeginPreparation).HasValue());

            REQUIRE(queue.Shutdown(context()).HasValue());
            REQUIRE(ledger.BeginShutdown(ledger.Context()).HasValue());
            const auto shutdown = ledger.Context().revision;
            REQUIRE(ledger.BeginShutdown(ledger.Context()).HasValue());
            CHECK(ledger.Context().revision == shutdown);
            CHECK(queue.Size() == 0);
            RequireError(reserve(arrival.operation, pendingPlan), FeatureBudgetCapacityExceeded);
            RequireError(reserve(arrival.operation, Plan()), SchedulerLifecycleUnavailable);
            CHECK(ledger.Runtime().Scheduler().ReservedCount() == 1);
            REQUIRE(ledger.Advance(ledger.Context(), retained.Value(), Transition::Shutdown).HasValue());
            RequireError(ledger.Advance(ledger.Context(), retained.Value(), Transition::Complete), CellOperationTransitionInvalid);
            const auto stopped = ledger.Advance(ledger.Context(), retained.Value(), Transition::AcknowledgeRetirement);
            REQUIRE(stopped.HasValue());
            CHECK(stopped.Value().Outcome() == StreamingCellOperationOutcome::Shutdown);
            REQUIRE(ledger.Release(ledger.Context(), retained.Value()).HasValue());
            RequireError(ledger.Advance(ledger.Context(), retained.Value(), Transition::AcknowledgeRetirement), FeatureBudgetStale);
            CHECK(ledger.State() == StreamingSchedulerAdmissionState::Draining);
            CHECK(ledger.Used(Axis::CpuResidentBytes).Value() == 12);

            REQUIRE(ledger.ReleaseShared(ledger.Context(), initialLease).HasValue());
            RequireError(ledger.BeginRetireShared(ledger.Context(), urgentLease.key, urgentLease.charge), SharedAssetLifecycleUnavailable);
            REQUIRE(ledger.ReleaseShared(ledger.Context(), urgentLease).HasValue());
            const auto retirement = ledger.BeginRetireShared(ledger.Context(), urgentLease.key, urgentLease.charge);
            REQUIRE(retirement.HasValue());
            CHECK(ledger.Used(Axis::GpuResidentBytes).Value() == 5);
            REQUIRE(ledger.AcknowledgeSharedRetired(ledger.Context(), retirement.Value()).HasValue());
            RequireError(ledger.AcknowledgeSharedRetired(ledger.Context(), retirement.Value()), FeatureBudgetStale);
            CHECK(ledger.State() == StreamingSchedulerAdmissionState::Closed);
            CHECK(ledger.Runtime().Scheduler().ReservedCapacityUnits() == 0);
            CHECK(ledger.SharedAssets().LeaseCount() == 0);
            CHECK(ledger.SharedAssets().ChargedCount() == 0);
            for (const auto &axis : residentCost.Entries())
                CHECK(ledger.Used(axis.dimension).Value() == 0);
        }

        TEST_CASE("Shutdown closes admission but drains old exact operations and cache charges",
                  "[unit][world_streaming][feature_budget]") {
            ResidentFixture fixture{20};
            auto &ledger = fixture.ledger;
            const auto &reservation = fixture.reservation;
            const auto &lease = fixture.lease;
            REQUIRE(ledger.BeginShutdown(ledger.Context()).HasValue());
            REQUIRE(ledger.BeginShutdown(ledger.Context()).HasValue());
            REQUIRE(ledger.State() == StreamingSchedulerAdmissionState::Draining);
            RequireError(Admit(ledger, Plan(), 2), SchedulerLifecycleUnavailable);
            REQUIRE(ledger.Advance(ledger.Context(), reservation, StreamingCellOperationTransition::Shutdown).HasValue());
            AcknowledgeOperationRetirement(ledger, reservation);
            REQUIRE(ledger.Runtime().State() == WorldStreamingRuntimeCompositionState::Closed);
            REQUIRE(ledger.State() == StreamingSchedulerAdmissionState::Draining);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 12);
            RetireCache(ledger, lease);
            REQUIRE(ledger.State() == StreamingSchedulerAdmissionState::Closed);
            REQUIRE(ledger.Used(Axis::CpuResidentBytes).Value() == 0);
            REQUIRE(ledger.BeginShutdown(ledger.Context()).HasValue());
        }
    }  // namespace
}  // namespace Horo::WorldStreaming
