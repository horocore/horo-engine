/**
 * @file SaveRepositoryQualification.cpp
 * @brief Deterministic owner-lane contention and receipt recovery for the volatile reference repository.
 */

#include "Horo/Runtime/Save/SaveRepository.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
    using namespace Horo;
    using namespace Horo::Runtime;
    using Status = SaveRepositoryStatus;
    using Commit = SaveOperationCommitOutcome;
    using Clock = std::chrono::steady_clock;

    constexpr std::size_t Waves = 64;
    constexpr std::size_t Batch = 256;
    constexpr std::size_t Payload = 128;
    constexpr std::size_t LoseEvery = 8;
    constexpr std::size_t RecordCount = Waves * Batch;
    constexpr SaveRepositoryLimits Limits{.operations = 4,
                                          .records = RecordCount,
                                          .payloadBytes = RecordCount * Payload,
                                          .receipts = Waves + 1,
                                          .batchRecords = Batch};

    /** @brief Fail qualification on a contract violation, independent of the timing samples. */
    void Check(bool condition, const char *reason) {
        if (!condition)
            throw std::runtime_error(reason);
    }

    /** @brief Unwrap the successful result or report its stable diagnostic code. */
    template <class T> T Require(Result<T> value) {
        if (value.HasError())
            throw std::runtime_error(value.ErrorValue().code.Value());
        return std::move(value).Value();
    }

    /** @brief Match both the error domain and the expected admission failure. */
    template <class T> void CheckError(const Result<T> &result, const ErrorCodeDescriptor &expected) {
        Check(result.HasError() && result.ErrorValue().domain.Value() == expected.domain.Value() &&
                  result.ErrorValue().code.Value() == expected.code.Value(),
              expected.code.Value().c_str());
    }

    /** @brief Big-endian suffixes keep numeric order identical to repository page order. */
    template <class T> T Id(std::size_t value) {
        SaveIdentityDetail::Bytes bytes{};
        for (auto it = bytes.rbegin(); value != 0 && it != bytes.rend(); ++it, value >>= 8U)
            *it = static_cast<std::uint8_t>(value);
        return Require(T::FromBytes(bytes));
    }

    /** @brief Generate the schema and fixed-width canonical payload for one logical world record. */
    SaveRepositoryRecord Row(std::size_t ordinal) {
        return {{SaveRepositoryKind::World, Id<SaveRecordId>(ordinal)},
                Require(SaveSchemaVersion::Create(1)),
                std::vector<std::byte>(Payload, static_cast<std::byte>(ordinal % 251))};
    }

    /** @brief Drive one isolated request to completion on an otherwise empty lane. */
    SaveRepositoryResult Run(ISaveRepository &store, const SaveRepositoryHead &head, const SaveRepositoryRequest &request) {
        const auto ticket = Require(store.Submit(head, request));
        Check(store.AdvanceOne(), "missing completion");
        return Require(store.Take(ticket));
    }

    /** @brief An exact replay retains the original publication epoch and revision. */
    void CheckCommit(const SaveRepositoryResult &reply, const SaveRepositoryHead &expected) {
        Check(reply.status == Status::Published && reply.commit == Commit::Committed && reply.head == expected,
              "receipt differs from the original publication");
    }

    /** @brief A rejected operation must have a definite non-commit outcome. */
    void CheckRejected(const SaveRepositoryResult &reply, Status reason) {
        Check(reply.status == reason && reply.commit == Commit::NotCommitted, "incorrect rejection or unexpected commit");
    }

    /** @brief Compare every key and byte against an independent ordinal oracle, including short final pages. */
    void VerifyCut(ISaveRepository &store, const SaveRepositoryHead &head, std::size_t count, bool canary = false) {
        SaveRepositoryQuery query{.maximumRecords = 193};
        std::size_t seen{};
        do {
            const auto page = Run(store, head, query);
            Check(page.status == Status::Page && page.head == head && !page.records.empty() && page.records.size() <= query.maximumRecords,
                  "inconsistent page");
            for (const auto &row : page.records) {
                Check(++seen <= count, "duplicate row");
                auto expected = Row(seen);
                if (canary && seen == 1)
                    expected.bytes.front() ^= std::byte{1};
                Check(row.key == expected.key && row.schema == expected.schema && row.bytes == expected.bytes,
                      "partial or displaced world record");
            }
            query.cursor = page.next;
            if (query.cursor)
                Check(query.cursor->head == head && query.cursor->after == page.records.back().key, "invalid continuation");
        } while (query.cursor);
        Check(seen == count && store.Health().head == head, "incomplete recovery point");
    }

    /** @brief Measure elapsed wall time without imposing a performance threshold. */
    std::int64_t Elapsed(Clock::time_point start) {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
    }

    /** @brief Latency covers submission of the first write through delivery after all four FIFO steps. */
    struct Measurements final {
        std::array<std::int64_t, Waves> latency{};
        std::size_t queuePeak{};
        std::size_t recoveries{};
        std::int64_t recoveryPeak{};
        std::uint64_t recoveredRevision{};
    };

    /** @brief Leave one old writer queued during handoff. Reconcile under the new authority before accepting the next wave. */
    void Recover(ISaveRepository &store, const SaveRepositoryHead &published, SaveRepositoryMutationId mutation, std::size_t rows) {
        const SaveRepositoryTransaction pending{Id<SaveRepositoryMutationId>(Waves * 3 + 1), {Row(1)}};
        const auto oldWriter = Require(store.Submit(published, pending));
        const auto fenced = Require(store.Fence(published));
        auto expected = published;
        ++expected.epoch;
        Check(fenced == expected, "handoff changed committed revision");
        Check(store.AdvanceOne(), "missing stale writer completion");
        CheckRejected(Require(store.Take(oldWriter)), Status::StaleHead);
        CheckError(store.Submit(published, pending), SaveErrors::GenerationStale);
        CheckCommit(Run(store, fenced, mutation), published);
        VerifyCut(store, fenced, rows);
        Check(store.Health().accepting && store.Health().outstanding == 0, "writer unavailable after handoff");
    }

    /** @brief Four logical writers share a head. The single owner schedules every interleaving explicitly. */
    void Race(ISaveRepository &store, std::size_t wave, Measurements &metrics) {
        const auto head = store.Health().head;
        auto published = head;
        ++published.revision;
        SaveRepositoryTransaction batch{Id<SaveRepositoryMutationId>(wave)};
        batch.records.reserve(Batch);
        for (std::size_t i = 1; i <= Batch; ++i)
            batch.records.push_back(Row((wave - 1) * Batch + i));
        auto contender = batch;
        contender.mutation = Id<SaveRepositoryMutationId>(Waves + wave);
        contender.records.front().bytes.front() ^= std::byte{1};
        const SaveRepositoryTransaction cancelled{Id<SaveRepositoryMutationId>(Waves * 2 + wave), {Row(1)}};
        CancellationSource stop;
        const auto started = Clock::now();
        const auto first = Require(store.Submit(head, batch));
        const auto competing = Require(store.Submit(head, contender));
        const auto retry = Require(store.Submit(head, batch));
        const auto aborted = Require(store.Submit(head, cancelled, stop.Token()));
        metrics.queuePeak = std::max(metrics.queuePeak, store.Health().outstanding);
        CheckError(store.Submit(head, batch), SaveErrors::LifecycleCapacityExceeded);
        stop.RequestCancellation();
        for (std::size_t i = 0; i < Limits.operations; ++i)
            Check(store.AdvanceOne(), "queue dropped admitted work");
        Check(!store.AdvanceOne(), "queue executed unexpected work");
        CheckError(store.Submit(head, batch), SaveErrors::LifecycleCapacityExceeded);
        const auto delivery = Require(store.Take(first));
        metrics.latency[wave - 1] = Elapsed(started);
        const bool lost = wave % LoseEvery == 0;
        const auto recoveryStart = Clock::now();
        if (!lost)
            CheckCommit(delivery, published);
        CheckRejected(Require(store.Take(aborted)), Status::Cancelled);
        CheckRejected(Require(store.Take(competing)), Status::StaleHead);
        const auto repeated = Require(store.Take(retry));
        CheckError(store.Take(retry), SaveErrors::OperationInvalid);
        const auto health = store.Health();
        Check(health.head == published && health.retainedReceipts == wave && health.payloadBytes == wave * Batch * Payload &&
                  health.outstanding == 0,
              "logical mutation published more than once or accounting drifted");
        if (lost) {
            Recover(store, published, batch.mutation, wave * Batch);
            ++metrics.recoveries;
            metrics.recoveryPeak = std::max(metrics.recoveryPeak, Elapsed(recoveryStart));
            metrics.recoveredRevision = store.Health().head.revision;
        }
        CheckCommit(repeated, published);
    }

    /** @brief A rejected multi-row write must not expose its first row. The subsequent canary proves the recovered writer works. */
    void CheckCapacity(ISaveRepository &store) {
        const auto full = store.Health().head;
        auto changed = Row(1);
        changed.bytes.front() ^= std::byte{1};
        SaveRepositoryTransaction update{Id<SaveRepositoryMutationId>(Waves * 3 + 2), {changed, Row(RecordCount + 1)}};
        CheckRejected(Run(store, full, update), Status::Capacity);
        VerifyCut(store, full, RecordCount);
        update.mutation = Id<SaveRepositoryMutationId>(Waves * 3 + 3);
        for (auto &row : update.records)
            row.bytes.resize(Payload / 2);
        CheckRejected(Run(store, full, update), Status::Capacity);
        VerifyCut(store, full, RecordCount);
        update = {Id<SaveRepositoryMutationId>(Waves * 3 + 4), {changed}};
        auto final = full;
        ++final.revision;
        CheckCommit(Run(store, full, update), final);
        CheckCommit(Run(store, full, update), final);
        update.records.front() = Row(1);
        CheckRejected(Run(store, full, update), Status::MutationMismatch);
        update.mutation = Id<SaveRepositoryMutationId>(Waves * 4);
        CheckRejected(Run(store, final, update), Status::Capacity);
        VerifyCut(store, final, RecordCount, true);
        Check(store.Health().retainedReceipts == Limits.receipts, "receipt accounting drifted");
    }

    /** @brief Verify the explicitly volatile boundary on a fresh instance without claiming crash recovery. */
    void CheckRestart(const SaveRepositoryScope &scope) {
        auto fresh = Require(CreateMemorySaveRepository(scope, Limits));
        const auto query = Run(*fresh, fresh->Health().head, Id<SaveRepositoryMutationId>(1));
        Check(query.status == Status::UnknownMutation && query.commit == Commit::Unknown && fresh->Health().payloadBytes == 0,
              "fresh instance invented a receipt");
        fresh->Close();
    }

    /** @brief Time the complete ingestion workload, including recovery scans. Verify capacity and shutdown separately. */
    void Qualify() {
        const SaveRepositoryScope scope{Id<ProductStorageId>(1), Id<EnvironmentStorageId>(2), Id<ServerStorageOwnerId>(3),
                                        Id<SaveWorldId>(4),      Id<SavePartitionId>(5),      Id<SaveTimelineId>(6)};
        auto store = Require(CreateMemorySaveRepository(scope, Limits));
        Check(store->Health().capability == SaveRepositoryCapability::Volatile, "unexpected persistence guarantee");
        const auto initialRevision = store->Health().head.revision;
        Measurements metrics;
        const auto start = Clock::now();
        for (std::size_t wave = 1; wave <= Waves; ++wave)
            Race(*store, wave, metrics);
        const auto elapsed = Elapsed(start);
        Check(metrics.recoveries == Waves / LoseEvery && metrics.queuePeak == Limits.operations, "incomplete fault schedule");
        Check(metrics.recoveredRevision == initialRevision + Waves, "recovery did not reach the final ingestion revision");
        CheckCapacity(*store);
        const auto health = store->Health();
        const auto pending = Require(store->Submit(health.head, SaveRepositoryQuery{}));
        store->Close();
        CheckError(store->Submit(health.head, SaveRepositoryQuery{}), SaveErrors::LifecycleUnavailable);
        Check(store->AdvanceOne(), "shutdown lost a ticket");
        CheckRejected(Require(store->Take(pending)), Status::Cancelled);
        Check(store->Health().outstanding == 0, "shutdown leaked a ticket");
        store.reset();
        CheckRestart(scope);

        std::ranges::sort(metrics.latency);
        std::cout << "workload=world_fifo_v1 backend=memory durability=volatile scope=single_partition"
                  << " guarantees=atomic_batch,epoch_fence,instance_receipts platform=" << SAVE_BENCH_PLATFORM
                  << " config=" << SAVE_BENCH_CONFIG << " records=" << RecordCount << " batch=" << Batch
                  << " rows_per_second=" << RecordCount * 1.0e9 / std::max<std::int64_t>(1, elapsed)
                  << " wave_p50_ns=" << metrics.latency[(Waves - 1) / 2] << " wave_p95_ns=" << metrics.latency[(Waves * 95 - 1) / 100]
                  << " payload_bytes=" << health.payloadBytes << " record_descriptor_bytes=" << RecordCount * sizeof(SaveRepositoryRecord)
                  << " queue_peak=" << metrics.queuePeak << " wave_retries=" << Waves << " wave_conflicts=" << Waves
                  << " wave_cancelled=" << Waves << " lost_ack_every=" << LoseEvery << " handoffs=" << metrics.recoveries
                  << " recovery_peak_ns=" << metrics.recoveryPeak << " recovered_revision=" << metrics.recoveredRevision
                  << " lost_revisions=" << (initialRevision + Waves - metrics.recoveredRevision) << " receipts=" << health.retainedReceipts
                  << " fresh_instance=unknown_mutation\n";
    }
}  // namespace

int main() {
    try {
        Qualify();
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "repository qualification failed: " << error.what() << '\n';
        return 1;
    }
}
