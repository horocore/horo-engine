#include "Horo/Application/SaveRepositoryStorage.h"
#include "SaveTemporaryDirectory.h"

#include <catch2/catch_test_macros.hpp>
#include <sqlite3.h>

namespace Horo::Runtime {
    namespace {
        using namespace Horo::Application;
        using Layout = SaveRepositoryLayout;
        using Status = SaveRepositoryStatus;
        constexpr Layout layouts[]{Layout::TransactionalRecords, Layout::ImmutableBlobs};

        template <class T> T Id(std::uint8_t n) {
            SaveIdentityDetail::Bytes raw{};
            raw.back() = n;
            return T::FromBytes(raw).Value();
        }

        SaveRepositoryScope Authority() {
            return {Id<ProductStorageId>(1), Id<EnvironmentStorageId>(2), Id<ServerStorageOwnerId>(3),
                    Id<SaveWorldId>(4),      Id<SavePartitionId>(5),      Id<SaveTimelineId>(6)};
        }

        SaveRepositoryTransaction Batch(std::uint8_t n) {
            return {Id<SaveRepositoryMutationId>(n),
                    {{{SaveRepositoryKind::World, Id<SaveRecordId>(1)}, SaveSchemaVersion::Create(2).Value(), {std::byte{n}}},
                     {{SaveRepositoryKind::Character, Id<SaveRecordId>(2)}, SaveSchemaVersion::Create(1).Value(), {std::byte{n}}}}};
        }

        SaveRepositoryResult Deliver(ISaveRepository &store, SaveRepositoryHead head, const SaveRepositoryRequest &request) {
            auto ticket = store.Submit(head, request);
            REQUIRE(ticket.HasValue());
            REQUIRE(store.AdvanceOne());
            return store.Take(ticket.Value()).Value();
        }

        void Conformance(ISaveRepository &store) {
            auto head = store.Health().head;
            auto foreign = head;
            foreign.scope.partition = Id<SavePartitionId>(10);
            CHECK(store.Submit(foreign, Batch(1)).HasError());
            auto first = store.Submit(head, Batch(1)).Value();
            auto racing = store.Submit(head, Batch(2)).Value();
            REQUIRE(store.AdvanceOne());
            REQUIRE(store.AdvanceOne());
            CHECK(store.Take(racing).Value().status == Status::StaleHead);
            auto result = store.Take(first).Value();
            REQUIRE(result.status == Status::Published);
            CHECK(Deliver(store, head, Batch(1)).head == result.head);
            auto mismatch = Batch(1);
            mismatch.records.front().bytes.clear();
            mismatch.records.front().bytes.push_back(std::byte{9});
            CHECK(Deliver(store, head, mismatch).status == Status::MutationMismatch);
            auto page = Deliver(store, result.head, SaveRepositoryQuery{1});
            REQUIRE(page.next);
            CHECK(Deliver(store, result.head, SaveRepositoryQuery{1, page.next}).records.at(0).key.kind == SaveRepositoryKind::Character);
            CancellationSource stop;
            auto pending = store.Submit(result.head, Batch(2), stop.Token()).Value();
            stop.RequestCancellation();
            REQUIRE(store.AdvanceOne());
            CHECK(store.Take(pending).Value().status == Status::Cancelled);
            auto next = store.Fence(result.head).Value();
            CHECK(store.Submit(result.head, Batch(2)).HasError());
            CHECK(Deliver(store, next, Batch(1).mutation).head == result.head);
            auto last = store.Submit(next, Batch(2)).Value();
            store.Close();
            REQUIRE(store.AdvanceOne());
            CHECK(store.Take(last).Value().status == Status::Cancelled);
        }

        TEST_CASE("Repository implementations share admission, paging, cancellation and fencing", "[save][repository]") {
            Conformance(*CreateMemorySaveRepository(Authority()).Value());
            for (auto layout : layouts) {
                SaveFilesystemTest::TemporaryDirectory temporary;
                SaveRepositoryStorage storage{temporary.Path() / "test.db", layout};
                auto store = OpenSaveRepository(storage, Authority()).Value();
                CHECK(store->Health().capability == SaveRepositoryCapability::Durable);
                Conformance(*store);
            }
        }

        TEST_CASE("Repository reopen recovers an uncollected receipt and preserves the exclusive writer epoch", "[save][repository]") {
            for (auto layout : layouts) {
                SaveFilesystemTest::TemporaryDirectory temporary;
                SaveRepositoryStorage storage{temporary.Path() / u8"kayıt.db", layout};
                auto store = OpenSaveRepository(storage, Authority()).Value();
                CHECK(OpenSaveRepository(storage, Authority()).HasError());
                auto head = store->Health().head;
                REQUIRE(store->Submit(head, Batch(1)).HasValue());
                REQUIRE(store->AdvanceOne());
                auto fenced = store->Fence(store->Health().head).Value();
                store.reset();
                auto foreign = Authority();
                foreign.world = Id<SaveWorldId>(20);
                CHECK(OpenSaveRepository(storage, foreign).HasError());
                CHECK(OpenSaveRepository(storage, Authority(), {.records = 1}).HasError());
                store = OpenSaveRepository(storage, Authority()).Value();
                CHECK(store->Health().head == fenced);
                CHECK(Deliver(*store, fenced, Batch(1).mutation).head.epoch == head.epoch);
                CHECK(Deliver(*store, fenced, Batch(2)).status == Status::Published);
                store.reset();
                store = OpenSaveRepository(storage, Authority()).Value();
                auto page = Deliver(*store, store->Health().head, SaveRepositoryQuery{});
                REQUIRE(page.records.size() == 2);
                CHECK(page.records.back().bytes == Batch(2).records.back().bytes);
            }
        }

        void FixtureSql(const SaveRepositoryStorage &storage, const char *sql) {
            sqlite3 *raw{};
            const auto file = storage.file.u8string();
            auto rc = sqlite3_open_v2(reinterpret_cast<const char *>(file.c_str()), &raw, SQLITE_OPEN_READWRITE, nullptr);
            std::unique_ptr<sqlite3, decltype(&sqlite3_close_v2)> db{raw, sqlite3_close_v2};
            REQUIRE(rc == SQLITE_OK);
            REQUIRE(sqlite3_exec(raw, sql, nullptr, nullptr, nullptr) == SQLITE_OK);
        }

        TEST_CASE("An interrupted repository batch cannot publish a partial row, object or receipt", "[save][repository]") {
            for (auto layout : layouts) {
                SaveFilesystemTest::TemporaryDirectory temporary;
                SaveRepositoryStorage storage{temporary.Path() / "test.db", layout};
                auto store = OpenSaveRepository(storage, Authority()).Value();
                auto head = Deliver(*store, store->Health().head, Batch(1)).head;
                store.reset();
                FixtureSql(storage,
                           "CREATE TRIGGER stop_write BEFORE INSERT ON records WHEN NEW.kind=2 BEGIN SELECT RAISE(ABORT,'fixture'); END;");
                store = OpenSaveRepository(storage, Authority()).Value();
                auto failed = Deliver(*store, head, Batch(2));
                CHECK(failed.status == Status::StorageFailed);
                CHECK(failed.commit == SaveOperationCommitOutcome::NotCommitted);
                CHECK_FALSE(store->Health().accepting);
                store.reset();
                FixtureSql(storage, "DROP TRIGGER stop_write; CREATE TEMP TABLE check_rows(n INTEGER CHECK(n=2)); INSERT INTO check_rows "
                                    "SELECT count(*) FROM records;");
                if (layout == Layout::ImmutableBlobs)
                    FixtureSql(storage, "CREATE TEMP TABLE check_objects(n INTEGER CHECK(n=1)); INSERT INTO check_objects SELECT count(*) "
                                        "FROM objects;");
                store = OpenSaveRepository(storage, Authority()).Value();
                CHECK(store->Health().head == head);
                CHECK(Deliver(*store, head, Batch(2).mutation).status == Status::UnknownMutation);
                auto page = Deliver(*store, head, SaveRepositoryQuery{});
                REQUIRE(page.records.size() == 2);
                CHECK(page.records.front().bytes == Batch(1).records.front().bytes);
                CHECK(Deliver(*store, head, Batch(2)).status == Status::Published);
            }
        }

        TEST_CASE("Repository replay refuses malformed history, unknown formats and incompatible layouts", "[save][repository]") {
            for (auto layout : layouts)
                DYNAMIC_SECTION("Layout " << static_cast<int>(layout)) {
                    SaveFilesystemTest::TemporaryDirectory temporary;
                    SaveRepositoryStorage storage{temporary.Path() / "test.db", layout, 2};
                    auto store = OpenSaveRepository(storage, Authority()).Value();
                    auto head = Deliver(*store, store->Health().head, Batch(1)).head;
                    CHECK(Deliver(*store, head, Batch(2)).status == Status::Capacity);
                    store.reset();
                    auto changed = storage;
                    changed.layout = layout == Layout::ImmutableBlobs ? Layout::TransactionalRecords : Layout::ImmutableBlobs;
                    CHECK(OpenSaveRepository(changed, Authority()).HasError());
                    changed = storage;
                    changed.historyBytes = 1;
                    CHECK(OpenSaveRepository(changed, Authority()).HasError());
                    FixtureSql(storage, "PRAGMA user_version=9");
                    CHECK(OpenSaveRepository(storage, Authority()).HasError());
                    FixtureSql(storage, "PRAGMA user_version=1");
                    REQUIRE(OpenSaveRepository(storage, Authority()).HasValue());
                    SECTION("Payload mismatch") {
                        FixtureSql(storage, layout == Layout::ImmutableBlobs ? "UPDATE objects SET content=x'00'"
                                                                             : "UPDATE records SET content=x'00'");
                    }
                    SECTION("Mismatched writer epoch") {
                        FixtureSql(storage, "UPDATE authority SET epoch=100");
                    }
                    SECTION("Missing receipt") {
                        FixtureSql(storage, "DELETE FROM receipts");
                    }
                    SECTION("Mismatched mutation identity") {
                        FixtureSql(storage, "UPDATE receipts SET mutation=x'00000000000000000000000000000009'");
                    }
                    CHECK(OpenSaveRepository(storage, Authority()).HasError());
                }
        }

        TEST_CASE("Offline repository recovery preserves an earlier cut, fenced receipts and later live progress",
                  "[save][repository][backup]") {
            for (auto layout : layouts) {
                SaveFilesystemTest::TemporaryDirectory temporary;
                SaveRepositoryStorage live{temporary.Path() / "live.db", layout};
                auto store = OpenSaveRepository(live, Authority()).Value();
                const auto initial = store->Health().head;
                auto published = Deliver(*store, initial, Batch(1));
                const auto head = store->Fence(published.head).Value();
                SaveRepositoryCopyTarget backup{temporary.Path() / u8"yedek-ü"};
                CHECK(BackupSaveRepository(live, head, backup).HasError());
                store.reset();
                CHECK(BackupSaveRepository(live, published.head, backup).HasError());
                REQUIRE_FALSE(std::filesystem::exists(backup.directory));
                auto retained = BackupSaveRepository(live, head, backup);
                REQUIRE(retained.HasValue());
                CHECK(retained.Value().history != Sha256Digest{});
                CHECK(BackupSaveRepository(live, head, backup).HasError());
                store = OpenSaveRepository(live, Authority()).Value();
                auto later = Deliver(*store, head, Batch(2)).head;
                REQUIRE(later.revision == head.revision + 1);
                SaveRepositoryCopyTarget restore{temporary.Path() / "recovery"};
                auto copy = RestoreSaveRepositoryBackup(retained.Value(), restore);
                REQUIRE(copy.HasValue());
                auto recovered = OpenSaveRepository(copy.Value(), Authority()).Value();
                REQUIRE(recovered->Health().head == head);
                CHECK(Deliver(*recovered, head, Batch(1).mutation).head == published.head);
                CHECK(Deliver(*recovered, head, Batch(2).mutation).status == Status::UnknownMutation);
                CHECK(Deliver(*recovered, head, SaveRepositoryQuery{}).records.at(0).bytes == Batch(1).records.at(0).bytes);
                CHECK(Deliver(*store, later, SaveRepositoryQuery{}).records.at(0).bytes == Batch(2).records.at(0).bytes);
                REQUIRE(Deliver(*recovered, head, Batch(3)).status == Status::Published);
                auto unchanged = OpenSaveRepository(retained.Value().storage, Authority()).Value();
                CHECK(unchanged->Health().head == head);
                CHECK(Deliver(*unchanged, head, Batch(3).mutation).status == Status::UnknownMutation);
            }
        }

        TEST_CASE("Repository copy rejects missing, cancelled, over-budget and divergent sources without replacing data",
                  "[save][repository][backup]") {
            SaveFilesystemTest::TemporaryDirectory temporary;
            SaveRepositoryStorage source{temporary.Path() / "source.db"};
            SaveRepositoryCopyTarget target{temporary.Path() / "backup"};
            SaveRepositoryHead empty{Authority(), 1, 1};
            CHECK(BackupSaveRepository(source, empty, target).HasError());
            CHECK_FALSE(std::filesystem::exists(source.file));
            auto first = OpenSaveRepository(source, Authority()).Value();
            auto head = Deliver(*first, empty, Batch(1)).head;
            first.reset();
            CancellationSource stop;
            stop.RequestCancellation();
            auto cancelled = target;
            cancelled.stop = stop.Token();
            CHECK(BackupSaveRepository(source, head, cancelled).HasError());
            auto tiny = target;
            tiny.maximumBytes = 1;
            CHECK(BackupSaveRepository(source, head, tiny).HasError());
            CHECK_FALSE(std::filesystem::exists(target.directory));
            auto backup = BackupSaveRepository(source, head, target).Value();
            SaveRepositoryStorage other{temporary.Path() / "other.db"};
            auto divergent = OpenSaveRepository(other, Authority()).Value();
            CHECK(Deliver(*divergent, empty, Batch(2)).head == head);
            divergent.reset();
            auto switched = backup;
            switched.storage = other;
            SaveRepositoryCopyTarget restore{temporary.Path() / "restored"};
            CHECK(RestoreSaveRepositoryBackup(switched, restore).HasError());
            CHECK_FALSE(std::filesystem::exists(restore.directory));
            FixtureSql(backup.storage, "UPDATE records SET content=x'00'");
            CHECK(RestoreSaveRepositoryBackup(backup, restore).HasError());
            CHECK_FALSE(std::filesystem::exists(restore.directory));
            CHECK(OpenSaveRepository(source, Authority()).Value()->Health().head == head);
        }
    }  // namespace
}  // namespace Horo::Runtime
