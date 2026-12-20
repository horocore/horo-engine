#include "Horo/Assets/AssetPayloadCache.h"
#include "Horo/WorldStreaming/SharedAssetResidency.h"
#include "Horo/WorldStreaming/WorldStreamingErrors.h"
#include "WorldStreamingTestUtils.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>

namespace Horo::WorldStreaming {
    namespace {
        using TestSupport::IdentityFrom;
        using TestSupport::RequireError;

        [[nodiscard]] StreamingBudgetAmounts Cost(const std::uint64_t cpu, const std::uint64_t gpu = 0) {
            const std::array amounts{
                StreamingBudgetAmount{StreamingBudgetDimension::CpuResidentBytes, cpu},
                StreamingBudgetAmount{StreamingBudgetDimension::GpuResidentBytes, gpu},
                StreamingBudgetAmount{StreamingBudgetDimension::StagingBytes, 0},
                StreamingBudgetAmount{StreamingBudgetDimension::IoBytesInFlight, 0},
                StreamingBudgetAmount{StreamingBudgetDimension::QueueScratchBytes, 0},
                StreamingBudgetAmount{StreamingBudgetDimension::RetiredBytes, 0},
                StreamingBudgetAmount{StreamingBudgetDimension::OwnerWorkNanoseconds, 0},
            };
            return StreamingBudgetAmounts::Create(amounts).Value();
        }

        [[nodiscard]] std::uint64_t CpuCharge(const SharedAssetResidencyLedger &ledger) {
            return ledger.Charged(StreamingBudgetDimension::CpuResidentBytes).Value();
        }

        [[nodiscard]] SharedAssetKey Key(const std::uint8_t asset = 1, const std::uint64_t revision = 1) {
            return {.asset = TestSupport::Asset(asset), .revision = IdentityFrom<SharedAssetRevision>(revision)};
        }

        [[nodiscard]] SharedAssetConsumer Consumer(const std::uint64_t generation = 1,
                                                   const std::optional<StreamingRuntimeServiceId> provider = std::nullopt,
                                                   const std::uint64_t epoch = 1) {
            return {.fence = {.partition = TestSupport::World(),
                              .epoch = IdentityFrom<PartitionEpoch>(epoch),
                              .cell = {1, 2, 3, 0, TestSupport::Layer()},
                              .generation = IdentityFrom<StreamingGeneration>(generation)},
                    .provider = provider};
        }

        [[nodiscard]] SharedAssetResidencyLedger Ledger(const std::uint64_t owner = 5, const std::uint64_t epoch = 1,
                                                        const SharedAssetResidencyLimits limits = {2, 3, Cost(100, 100)}) {
            auto result = SharedAssetResidencyLedger::Create(TestSupport::WorldOwner(owner, epoch), limits);
            REQUIRE(result.HasValue());
            return std::move(result).Value();
        }

        [[nodiscard]] Result<SharedAssetLease> Acquire(SharedAssetResidencyLedger &ledger, const SharedAssetKey &key,
                                                       const std::uint64_t bytes, const SharedAssetConsumer &consumer) {
            return ledger.Acquire(key, Cost(bytes), consumer, consumer.fence);
        }

        TEST_CASE("Shared asset revisions are charged once across cell and provider leases", "[unit][world_streaming][shared_asset]") {
            auto ledger = Ledger();
            const auto cell = Acquire(ledger, Key(), 60, Consumer()).Value();
            const auto provider = Acquire(ledger, Key(), 60, Consumer(1, IdentityFrom<StreamingRuntimeServiceId>(7))).Value();
            REQUIRE(ledger.ChargedCount() == 1);
            REQUIRE(CpuCharge(ledger) == 60);
            REQUIRE(ledger.LeaseCount() == 2);
            REQUIRE(ledger.Release(cell).HasValue());
            RequireError(ledger.BeginRetire(Key(), cell.charge), WorldStreamingErrors::SharedAssetLifecycleUnavailable);
            REQUIRE(ledger.Release(provider).HasValue());
            REQUIRE(CpuCharge(ledger) == 60);
            const auto retirement = ledger.BeginRetire(Key(), cell.charge).Value();
            RequireError(Acquire(ledger, Key(), 60, Consumer(2)), WorldStreamingErrors::SharedAssetLifecycleUnavailable);
            REQUIRE(ledger.AcknowledgeRetired(retirement).HasValue());
            REQUIRE(CpuCharge(ledger) == 0);
        }

        TEST_CASE("Cell inspection separates overlapping claimants and preserves retirement authority",
                  "[unit][world_streaming][shared_asset]") {
            auto ledger = Ledger();
            const auto owner = ledger.Owner();
            const auto cell = Acquire(ledger, Key(), 60, Consumer()).Value();
            const auto provider = Acquire(ledger, Key(), 60, Consumer(1, IdentityFrom<StreamingRuntimeServiceId>(7))).Value();
            const auto next = Acquire(ledger, Key(), 60, Consumer(2)).Value();
            const auto attempt = cell.consumer.fence;
            std::array<SharedAssetRetention, 2> rows{};
            RequireError(ledger.InspectCellRetention(owner, {}, rows), WorldStreamingErrors::SharedAssetInvalid);
            RequireError(ledger.InspectCellRetention(TestSupport::WorldOwner(6, 1), attempt, rows), WorldStreamingErrors::SharedAssetStale);
            RequireError(ledger.InspectCellRetention(owner, attempt, std::span{rows}.first(1)),
                         WorldStreamingErrors::SharedAssetCapacityExceeded);
            CHECK(rows.front() == SharedAssetRetention{});
            REQUIRE(ledger.CancelAttempt(attempt).HasValue());
            ledger.BeginShutdown();
            REQUIRE(ledger.InspectCellRetention(owner, attempt, rows).Value() == 2);
            CHECK(rows.front() == SharedAssetRetention{Key(), cell.charge, std::nullopt});
            CHECK(rows.back() == SharedAssetRetention{Key(), cell.charge, provider.consumer.provider});
            CHECK(ledger.LeaseCount() == 3);
            CHECK(CpuCharge(ledger) == 60);
            REQUIRE(ledger.Release(cell).HasValue());
            REQUIRE(ledger.Release(provider).HasValue());
            CHECK(ledger.InspectCellRetention(owner, attempt, rows).Value() == 0);
            CHECK(ledger.InspectCellRetention(owner, next.consumer.fence, rows).Value() == 1);
            REQUIRE(ledger.Release(next).HasValue());
            const auto retirement = ledger.BeginRetire(Key(), cell.charge).Value();
            REQUIRE(ledger.AcknowledgeRetired(retirement).HasValue());
            RequireError(ledger.InspectCellRetention(owner, attempt, rows), WorldStreamingErrors::SharedAssetLifecycleUnavailable);
        }

        TEST_CASE("Shared asset rejection never publishes a partial charge or duplicate lease", "[unit][world_streaming][shared_asset]") {
            auto ledger = Ledger();
            RequireError(Acquire(ledger, {}, 60, Consumer()), WorldStreamingErrors::SharedAssetInvalid);
            RequireError(Acquire(ledger, Key(), 0, Consumer()), WorldStreamingErrors::SharedAssetInvalid);
            RequireError(Acquire(ledger, Key(), 60, Consumer(1, std::nullopt, 2)), WorldStreamingErrors::SharedAssetStale);
            RequireError(ledger.Acquire(Key(), Cost(60), Consumer(), Consumer(2).fence), WorldStreamingErrors::SharedAssetStale);
            REQUIRE(ledger.ChargedCount() == 0);
            const auto first = Acquire(ledger, Key(), 60, Consumer()).Value();
            RequireError(Acquire(ledger, Key(), 60, Consumer()), WorldStreamingErrors::SharedAssetConflict);
            RequireError(Acquire(ledger, Key(), 61, Consumer(2)), WorldStreamingErrors::SharedAssetConflict);
            RequireError(Acquire(ledger, Key(2), 50, Consumer(2)), WorldStreamingErrors::SharedAssetCapacityExceeded);
            REQUIRE(ledger.ChargedCount() == 1);
            REQUIRE(CpuCharge(ledger) == 60);
            REQUIRE(ledger.LeaseCount() == 1);
            REQUIRE(ledger.Release(first).HasValue());
            RequireError(ledger.Release(first), WorldStreamingErrors::SharedAssetStale);
        }

        TEST_CASE("Shared asset limits bound entries and leases independently", "[unit][world_streaming][shared_asset]") {
            auto ledger = Ledger(5, 1, {1, 1, Cost(100, 100)});
            const auto first = Acquire(ledger, Key(), 20, Consumer()).Value();
            RequireError(Acquire(ledger, Key(2), 20, Consumer(2)), WorldStreamingErrors::SharedAssetCapacityExceeded);
            RequireError(Acquire(ledger, Key(), 20, Consumer(2)), WorldStreamingErrors::SharedAssetCapacityExceeded);
            REQUIRE(CpuCharge(ledger) == 20);
            REQUIRE(ledger.Release(first).HasValue());
            const auto retirement = ledger.BeginRetire(Key(), first.charge).Value();
            REQUIRE(ledger.AcknowledgeRetired(retirement).HasValue());
            REQUIRE(Acquire(ledger, Key(2), 100, Consumer(2)).HasValue());
        }

        TEST_CASE("Shared asset accounting preserves independent CPU and GPU limits", "[unit][world_streaming][shared_asset]") {
            auto ledger = Ledger(5, 1, {2, 2, Cost(100, 50)});
            const auto cell = Consumer();
            REQUIRE(ledger.Acquire(Key(), Cost(20, 40), cell, cell.fence).HasValue());
            const auto next = Consumer(2);
            RequireError(ledger.Acquire(Key(2), Cost(10, 20), next, next.fence), WorldStreamingErrors::SharedAssetCapacityExceeded);
            REQUIRE(CpuCharge(ledger) == 20);
            REQUIRE(ledger.Charged(StreamingBudgetDimension::GpuResidentBytes).Value() == 40);
            RequireError(ledger.Charged(StreamingBudgetDimension::Count), WorldStreamingErrors::BudgetDimensionUnsupported);
        }

        TEST_CASE("Late cache retirement cannot clear a successor charge for the same asset revision",
                  "[unit][world_streaming][shared_asset]") {
            auto ledger = Ledger();
            const auto first = Acquire(ledger, Key(), 40, Consumer()).Value();
            REQUIRE(ledger.Release(first).HasValue());
            const auto retired = ledger.BeginRetire(Key(), first.charge).Value();
            REQUIRE(ledger.AcknowledgeRetired(retired).HasValue());
            const auto next = Acquire(ledger, Key(), 40, Consumer(2)).Value();
            RequireError(ledger.BeginRetire(Key(), first.charge), WorldStreamingErrors::SharedAssetStale);
            RequireError(ledger.AcknowledgeRetired(retired), WorldStreamingErrors::SharedAssetStale);
            REQUIRE(CpuCharge(ledger) == 40);
            REQUIRE(ledger.LeaseCount() == 1);
            REQUIRE(ledger.Release(next).HasValue());
        }

        TEST_CASE("Cancellation and partition replacement retain old charges until exact retirement",
                  "[unit][world_streaming][shared_asset]") {
            auto old = Ledger();
            const auto oldLease = Acquire(old, Key(), 60, Consumer()).Value();
            REQUIRE(old.CancelAttempt(oldLease.consumer.fence).HasValue());
            REQUIRE(old.CancelAttempt(oldLease.consumer.fence).HasValue());
            RequireError(Acquire(old, Key(2), 10, Consumer()), WorldStreamingErrors::SharedAssetLifecycleUnavailable);
            auto replacement = Ledger(6, 2);
            const auto newLease = Acquire(replacement, Key(), 60, Consumer(1, std::nullopt, 2)).Value();
            old.BeginShutdown();
            RequireError(Acquire(old, Key(2), 10, Consumer(2)), WorldStreamingErrors::SharedAssetLifecycleUnavailable);
            RequireError(old.Release(newLease), WorldStreamingErrors::SharedAssetStale);
            REQUIRE(old.State() == SharedAssetResidencyState::Draining);
            REQUIRE(old.Release(oldLease).HasValue());
            REQUIRE(CpuCharge(old) == 60);
            const auto retirement = old.BeginRetire(Key(), oldLease.charge).Value();
            REQUIRE(old.AcknowledgeRetired(retirement).HasValue());
            REQUIRE(old.State() == SharedAssetResidencyState::Closed);
            REQUIRE(CpuCharge(replacement) == 60);
            REQUIRE(replacement.Release(newLease).HasValue());
        }

        TEST_CASE("Repeated world replacement isolates delayed asset retirement with identical content and charge numbers",
                  "[unit][world_streaming][shared_asset][qualification]") {
            struct DrainingWorld final {
                SharedAssetResidencyLedger ledger;
                SharedAssetRetirement retirement;
                Assets::AssetPayloadLease reader;
                Assets::AssetPayloadRetainedBytes retained;

                /** @brief Drain the original host only after its last external reader releases the payload. */
                void Finish() {
                    REQUIRE(ledger.State() == SharedAssetResidencyState::Draining);
                    REQUIRE(retained.Bytes() > 0);
                    REQUIRE(CpuCharge(ledger) == retained.Bytes());
                    reader = {};
                    REQUIRE(retained.Bytes() == 0);
                    REQUIRE(ledger.AcknowledgeRetired(retirement).HasValue());
                    REQUIRE(CpuCharge(ledger) == 0);
                    REQUIRE(ledger.State() == SharedAssetResidencyState::Closed);
                }
            };

            std::optional<DrainingWorld> previous;
            const std::array<std::byte, 64> payload{};
            const auto provider = IdentityFrom<StreamingRuntimeServiceId>(7);
            for (std::uint64_t epoch = 1; epoch <= 64; ++epoch) {
                CAPTURE(epoch);
                auto cache = Assets::AssetPayloadCache::Create(1, 128).Value();
                auto cellPin = cache->Admit(payload).Value();
                auto reader = cache->Admit(payload).Value();  // Independent pin that outlives both consumers.
                REQUIRE(cellPin.SharesAllocationWith(reader));
                const auto retained = cache->ObserveRetainedPayloadBytes();
                const auto bytes = retained.Bytes();
                REQUIRE(bytes >= payload.size());
                auto ledger = Ledger(epoch, epoch, {1, 2, Cost(bytes)});
                const auto cell = Acquire(ledger, Key(), bytes, Consumer(1, std::nullopt, epoch)).Value();
                const auto service = Acquire(ledger, Key(), bytes, Consumer(1, provider, epoch)).Value();
                REQUIRE(service.charge == cell.charge);
                REQUIRE(CpuCharge(ledger) == bytes);
                REQUIRE(ledger.CancelAttempt(cell.consumer.fence).HasValue());
                REQUIRE(ledger.Release(cell).HasValue());
                cellPin = {};
                RequireError(ledger.BeginRetire(Key(), cell.charge), WorldStreamingErrors::SharedAssetLifecycleUnavailable);
                RequireError(Acquire(ledger, Key(2), bytes, Consumer(2, std::nullopt, epoch)),
                             WorldStreamingErrors::SharedAssetCapacityExceeded);
                REQUIRE(ledger.Release(service).HasValue());
                const auto retirement = ledger.BeginRetire(Key(), service.charge).Value();
                ledger.BeginShutdown();
                cache.reset();

                // Both ledgers are retiring the same logical content. Only the host lifetime distinguishes their tickets.
                if (previous) {
                    REQUIRE(previous->retirement.key == retirement.key);
                    REQUIRE(previous->retirement.charge == retirement.charge);
                    REQUIRE(previous->retirement.owner != retirement.owner);
                    REQUIRE(previous->reader.Digest() == reader.Digest());
                    REQUIRE_FALSE(previous->reader.SharesAllocationWith(reader));
                    previous->Finish();
                    RequireError(ledger.AcknowledgeRetired(previous->retirement), WorldStreamingErrors::SharedAssetStale);
                    REQUIRE(ledger.State() == SharedAssetResidencyState::Draining);
                    REQUIRE(CpuCharge(ledger) == bytes);
                    REQUIRE(retained.Bytes() == bytes);
                }
                previous.emplace(std::move(ledger), retirement, std::move(reader), retained);
            }
            REQUIRE(previous.has_value());
            previous->Finish();
        }

        TEST_CASE("Consecutive cancelled cell loads reuse one bounded slot through exact payload retirement",
                  "[unit][world_streaming][shared_asset]") {
            auto ledger = Ledger(5, 1, {1, 1, Cost(40)});
            for (std::uint64_t generation = 1; generation <= 64; ++generation) {
                const auto consumer = Consumer(generation);
                const auto lease = Acquire(ledger, Key(), 40, consumer).Value();
                REQUIRE(ledger.CancelAttempt(consumer.fence).HasValue());
                REQUIRE(ledger.Release(lease).HasValue());
                const auto retirement = ledger.BeginRetire(Key(), lease.charge).Value();
                CHECK(CpuCharge(ledger) == 40);
                REQUIRE(ledger.AcknowledgeRetired(retirement).HasValue());
                CHECK(CpuCharge(ledger) == 0);
            }
            for (const auto generation : {1U, 32U, 64U})
                RequireError(Acquire(ledger, Key(), 40, Consumer(generation)), WorldStreamingErrors::SharedAssetLifecycleUnavailable);
        }

        TEST_CASE("Cancelled cell and provider leases share their charge with a successor under pressure",
                  "[unit][world_streaming][shared_asset]") {
            auto ledger = Ledger(5, 1, {1, 2, Cost(40)});
            const auto cell = Acquire(ledger, Key(), 40, Consumer()).Value();
            const auto provider = Acquire(ledger, Key(), 40, Consumer(1, IdentityFrom<StreamingRuntimeServiceId>(7))).Value();
            REQUIRE(ledger.CancelAttempt(cell.consumer.fence).HasValue());
            RequireError(Acquire(ledger, Key(), 40, cell.consumer), WorldStreamingErrors::SharedAssetLifecycleUnavailable);
            RequireError(Acquire(ledger, Key(), 40, provider.consumer), WorldStreamingErrors::SharedAssetLifecycleUnavailable);
            RequireError(Acquire(ledger, Key(), 40, Consumer(2)), WorldStreamingErrors::SharedAssetCapacityExceeded);
            CHECK(ledger.LeaseCount() == 2);
            REQUIRE(ledger.Release(cell).HasValue());
            const auto successor = Acquire(ledger, Key(), 40, Consumer(2)).Value();
            CHECK(successor.id.Value() == provider.id.Value() + 1);
            CHECK(successor.charge == cell.charge);
            REQUIRE(ledger.Release(provider).HasValue());
            RequireError(ledger.BeginRetire(Key(), cell.charge), WorldStreamingErrors::SharedAssetLifecycleUnavailable);
            REQUIRE(ledger.Release(successor).HasValue());
            const auto retirement = ledger.BeginRetire(Key(), successor.charge).Value();
            CHECK(CpuCharge(ledger) == 40);
            REQUIRE(ledger.AcknowledgeRetired(retirement).HasValue());
            CHECK(CpuCharge(ledger) == 0);
        }

        TEST_CASE("Cancelled generation ranges preserve gaps and other cells at capacity", "[unit][world_streaming][shared_asset]") {
            auto ledger = Ledger(5, 1, {1, 2, Cost(40)});
            constexpr auto last = std::numeric_limits<std::uint64_t>::max();
            REQUIRE(ledger.CancelAttempt(Consumer(last).fence).HasValue());
            REQUIRE(ledger.CancelAttempt(Consumer(last - 1).fence).HasValue());
            REQUIRE(ledger.CancelAttempt(Consumer(last - 3).fence).HasValue());
            const auto gap = Consumer(last - 2);
            auto other = gap;
            ++other.fence.cell.x;
            RequireError(ledger.CancelAttempt(other.fence), WorldStreamingErrors::SharedAssetCapacityExceeded);
            const auto lease = Acquire(ledger, Key(), 40, gap).Value();
            REQUIRE(ledger.CancelAttempt(gap.fence).HasValue());
            REQUIRE(ledger.CancelAttempt(gap.fence).HasValue());
            REQUIRE(ledger.Release(lease).HasValue());
            for (const auto generation : {last - 3, last - 2, last - 1, last})
                RequireError(Acquire(ledger, Key(), 40, Consumer(generation)), WorldStreamingErrors::SharedAssetLifecycleUnavailable);
            const auto independent = Acquire(ledger, Key(), 40, other).Value();
            REQUIRE(ledger.CancelAttempt(other.fence).HasValue());
            REQUIRE(ledger.Release(independent).HasValue());
            RequireError(Acquire(ledger, Key(), 40, other), WorldStreamingErrors::SharedAssetLifecycleUnavailable);
            REQUIRE(Acquire(ledger, Key(), 40, Consumer(1)).HasValue());
        }

        TEST_CASE("Moving shared asset authority closes moved-from admission", "[unit][world_streaming][shared_asset]") {
            auto source = Ledger();
            const auto lease = Acquire(source, Key(), 40, Consumer()).Value();
            auto destination = std::move(source);
            REQUIRE(source.State() == SharedAssetResidencyState::Closed);
            RequireError(Acquire(source, Key(2), 10, Consumer(2)), WorldStreamingErrors::SharedAssetLifecycleUnavailable);
            REQUIRE(destination.Release(lease).HasValue());
            const auto retirement = destination.BeginRetire(Key(), lease.charge).Value();
            REQUIRE(destination.AcknowledgeRetired(retirement).HasValue());
        }
    }  // namespace
}  // namespace Horo::WorldStreaming
