#include "AllocationProbe.h"
#include "Horo/Runtime/Save/SaveRepository.h"

#include <catch2/catch_test_macros.hpp>

namespace Horo::Runtime {
    namespace {
        using Status = SaveRepositoryStatus;
        using Kind = SaveRepositoryKind;

        template <class T> T RepositoryId(std::uint8_t suffix) {
            SaveIdentityDetail::Bytes id{};
            id.back() = suffix;
            return T::FromBytes(id).Value();
        }

        SaveRepositoryScope Scope() {
            return {RepositoryId<ProductStorageId>(1), RepositoryId<EnvironmentStorageId>(2), RepositoryId<ServerStorageOwnerId>(3),
                    RepositoryId<SaveWorldId>(4),      RepositoryId<SavePartitionId>(5),      RepositoryId<SaveTimelineId>(6)};
        }

        SaveRepositoryRecord Row(std::uint8_t id, Kind kind = Kind::World) {
            return {{kind, RepositoryId<SaveRecordId>(id)}, SaveSchemaVersion::Create(1).Value(), {std::byte{id}}};
        }

        SaveRepositoryTransaction Write(std::uint8_t id) {
            return {RepositoryId<SaveRepositoryMutationId>(id), {Row(id)}};
        }

        SaveRepositoryResult Run(ISaveRepository &store, const SaveRepositoryHead &head, const SaveRepositoryRequest &request) {
            const auto admitted = store.Submit(head, request);
            REQUIRE(admitted.HasValue());
            REQUIRE(store.AdvanceOne());
            auto reply = store.Take(admitted.Value());
            REQUIRE(reply.HasValue());
            return std::move(reply).Value();
        }

        TEST_CASE("Server repository admission is explicit and bounded", "[save][repository]") {
            auto nullStore = CreateNullSaveRepository().Value();
            CHECK(nullStore->Health().capability == SaveRepositoryCapability::Unsupported);
            CHECK(nullStore->Submit({Scope(), 1, 1}, Write(1)).HasError());
            CHECK_FALSE(nullStore->AdvanceOne());
            CHECK(CreateMemorySaveRepository({}).HasError());
            CHECK(CreateMemorySaveRepository(Scope(), {.operations = 0}).HasError());
            auto store = CreateMemorySaveRepository(Scope(), {.operations = 1}).Value();
            auto head = store->Health().head;
            CHECK(store->Health().capability == SaveRepositoryCapability::Volatile);
            auto foreign = head;
            foreign.scope.owner = RepositoryId<ServerStorageOwnerId>(8);
            CHECK(store->Submit(foreign, Write(1)).HasError());
            auto duplicate = Write(1);
            duplicate.records.push_back(Row(1));
            CHECK(store->Submit(head, duplicate).HasError());
            const auto ticket = store->Submit(head, Write(1)).Value();
            CHECK(store->Take(ticket).HasError());
            REQUIRE(store->AdvanceOne());
            CHECK(store->Submit(head, Write(2)).HasError());
            CHECK(store->Take(ticket).Value().commit == SaveOperationCommitOutcome::Committed);
            CHECK(store->Take(ticket).HasError());
            CHECK(store->Health().outstanding == 0);
        }

        TEST_CASE("A replacement repository cannot deliver a previous instance's ticket", "[save][repository]") {
            auto first = CreateMemorySaveRepository(Scope()).Value();
            auto second = CreateMemorySaveRepository(Scope()).Value();
            const auto prior = first->Submit(first->Health().head, Write(1)).Value();
            const auto current = second->Submit(second->Health().head, Write(2)).Value();
            REQUIRE(second->AdvanceOne());
            CHECK(second->Take(prior).HasError());
            CHECK(second->Take(current).HasValue());
        }

        TEST_CASE("Two simultaneous writers cannot both advance the same head", "[save][repository]") {
            auto store = CreateMemorySaveRepository(Scope()).Value();
            const auto head = store->Health().head;
            auto batch = Write(1);
            batch.records.push_back(Row(2, Kind::Account));
            batch.records.push_back(Row(3, Kind::Character));
            auto first = store->Submit(head, batch).Value();
            auto second = store->Submit(head, Write(2)).Value();
            batch.records.front().bytes.clear();
            REQUIRE(store->AdvanceOne());
            REQUIRE(store->AdvanceOne());
            CHECK(store->Take(second).Value().status == Status::StaleHead);
            auto current = store->Take(first).Value().head;
            CHECK(current.revision == head.revision + 1);
            const auto page = Run(*store, current, SaveRepositoryQuery{.maximumRecords = 2});
            REQUIRE(page.next);
            REQUIRE(page.records.size() == 2);
            CHECK(page.records.front().bytes == Row(1).bytes);
            const SaveRepositoryQuery more{2, page.next};
            const auto last = Run(*store, current, more);
            REQUIRE(last.records.size() == 1);
            CHECK(last.records.front().key.kind == Kind::Character);
            CHECK_FALSE(last.next);
            CHECK(Run(*store, current, Write(2)).status == Status::Published);
            CHECK(Run(*store, current, more).status == Status::StaleHead);
            CHECK(store->Submit(store->Health().head, more).HasError());
        }

        TEST_CASE("Retries recover the original receipt even after later commits and writer handoff", "[save][repository]") {
            auto store = CreateMemorySaveRepository(Scope(), {.receipts = 2}).Value();
            const auto initial = store->Health().head;
            const auto published = Run(*store, initial, Write(1));
            REQUIRE(published.status == Status::Published);
            REQUIRE(Run(*store, published.head, Write(2)).status == Status::Published);
            auto changed = Write(1);
            changed.records.front().bytes.push_back(std::byte{9});
            CHECK(Run(*store, initial, changed).status == Status::MutationMismatch);
            CHECK(Run(*store, initial, Write(1)).head == published.head);
            CHECK(store->Health().retainedReceipts == 2);
            const auto full = store->Health().head;
            CHECK(Run(*store, full, Write(3)).status == Status::Capacity);
            auto queued = store->Submit(full, Write(4)).Value();
            const auto next = store->Fence(full).Value();
            REQUIRE(store->AdvanceOne());
            CHECK(store->Take(queued).Value().status == Status::StaleHead);
            CHECK(store->Submit(full, SaveRepositoryQuery{}).HasError());
            CHECK(Run(*store, next, Write(1).mutation).head == published.head);
            CHECK(Run(*store, next, Write(3).mutation).commit == SaveOperationCommitOutcome::Unknown);
            CHECK(store->Health().head == next);
        }

        TEST_CASE("A rejected batch preserves its marker and every record", "[save][repository]") {
            auto store = CreateMemorySaveRepository(Scope(), {.records = 3, .payloadBytes = 3}).Value();
            auto batch = Write(1);
            batch.records.push_back(Row(5, Kind::Checkpoint));
            const auto head = Run(*store, store->Health().head, batch).head;
            batch.mutation = Write(2).mutation;
            batch.records.front().bytes.front() = std::byte{7};
            CHECK(Run(*store, head, batch).status == Status::MarkerExists);
            batch.records = {Row(2), Row(3)};
            CHECK(Run(*store, head, batch).status == Status::Capacity);
            CHECK(store->Health().head == head);
            CHECK(store->Health().payloadBytes == 2);
            const auto page = Run(*store, head, SaveRepositoryQuery{});
            REQUIRE(page.records.size() == 2);
            CHECK(page.records.front().bytes == Row(1).bytes);
            CHECK(page.records.back().key.kind == Kind::Checkpoint);
        }

        TEST_CASE("A dirty cell commit does not copy a dormant cell payload", "[save][repository][cell]") {
            auto store = CreateMemorySaveRepository(Scope()).Value();
            constexpr std::size_t dormantBytes = 1024 * 1024;
            auto batch = Write(1);
            batch.records.front().bytes.resize(dormantBytes);
            const auto prior = Run(*store, store->Health().head, batch);
            REQUIRE(prior.status == Status::Published);
            const auto ticket = store->Submit(prior.head, Write(2)).Value();
            Tests::AllocationProbe::Measurement allocations;
            bool advanced{};
            {
                Tests::AllocationProbe::ScopedMeasurement probe;
                advanced = store->AdvanceOne();
                allocations = probe.Snapshot();
            }
            REQUIRE(advanced);
            REQUIRE(store->Take(ticket).Value().status == Status::Published);
            CHECK(allocations.largestRequest < dormantBytes);
            CHECK(store->Health().payloadBytes == dormantBytes + 1);
            const auto page = Run(*store, store->Health().head, SaveRepositoryQuery{});
            REQUIRE(page.records.size() == 2);
            CHECK(page.records.front().bytes == batch.records.front().bytes);
        }

        TEST_CASE("Failed cell staging preserves all rows and mutation receipts", "[save][repository][cell]") {
            bool reachedCommit{};
            for (std::size_t failure = 0; failure < 64 && !reachedCommit; ++failure) {
                auto store = CreateMemorySaveRepository(Scope()).Value();
                const auto prior = Run(*store, store->Health().head, Write(1));
                auto update = Write(2);
                update.records.insert(update.records.begin(), Row(1));
                update.records.front().bytes.front() = std::byte{99};
                const auto ticket = store->Submit(prior.head, update).Value();
                bool advanced{};
                {
                    Tests::AllocationProbe::ScopedFailure inject(failure);
                    advanced = store->AdvanceOne();
                }
                REQUIRE(advanced);
                const auto reply = store->Take(ticket).Value();
                reachedCommit = reply.status == Status::Published;
                if (reachedCommit) {
                    CHECK(failure > 0);
                    CHECK(store->Health().retainedReceipts == 2);
                    break;
                }
                REQUIRE(reply.status == Status::AllocationFailed);
                CHECK(store->Health().head == prior.head);
                CHECK(store->Health().retainedReceipts == 1);
                const auto page = Run(*store, prior.head, SaveRepositoryQuery{});
                REQUIRE(page.records.size() == 1);
                CHECK(page.records.front().bytes == Row(1).bytes);
                CHECK(Run(*store, prior.head, update).status == Status::Published);
            }
            CHECK(reachedCommit);
        }

        TEST_CASE("Close drains admitted repository tickets without relabelling a committed write", "[save][repository]") {
            auto store = CreateMemorySaveRepository(Scope()).Value();
            const auto head = store->Health().head;
            CancellationSource stop;
            const auto first = store->Submit(head, Write(1), stop.Token()).Value();
            const auto second = store->Submit(head, Write(2), stop.Token()).Value();
            REQUIRE(store->AdvanceOne());
            stop.RequestCancellation();
            REQUIRE(store->AdvanceOne());
            const auto last = store->Submit(store->Health().head, Write(3)).Value();
            store->Close();
            CHECK_FALSE(store->Health().accepting);
            CHECK(store->Submit(store->Health().head, Write(4)).HasError());
            REQUIRE(store->AdvanceOne());
            CHECK_FALSE(store->AdvanceOne());
            CHECK(store->Take(last).Value().status == Status::Cancelled);
            CHECK(store->Take(second).Value().status == Status::Cancelled);
            CHECK(store->Take(first).Value().commit == SaveOperationCommitOutcome::Committed);
            CHECK(store->Health().retainedReceipts == 1);
        }
    }  // namespace
}  // namespace Horo::Runtime
