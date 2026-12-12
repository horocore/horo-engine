#include "Horo/Runtime/Save/SaveRepositoryCell.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Runtime {
    namespace {
        template <class T> T CellId(std::uint8_t suffix) {
            SaveIdentityDetail::Bytes bytes{};
            bytes.back() = suffix;
            return T::FromBytes(bytes).Value();
        }

        /** @brief Two independently streamed cells sharing one isolated, volatile server partition. */
        struct Cells final {
            SaveRepositoryScope scope{CellId<ProductStorageId>(1), CellId<EnvironmentStorageId>(2), CellId<ServerStorageOwnerId>(3),
                                      CellId<SaveWorldId>(4),      CellId<SavePartitionId>(5),      CellId<SaveTimelineId>(6)};
            std::unique_ptr<ISaveRepository> store = CreateMemorySaveRepository(scope).Value();
            SaveRepositoryHead head = store->Health().head;
            SaveRepositoryCellBaseline a{{CellId<SaveAssetId>(7), -2, 1, 2, 3, 0}, 11, SaveSchemaVersion::Create(2).Value()};
            SaveRepositoryCellBaseline b{{CellId<SaveAssetId>(7), -2, 1, 2, 3, 512}, 11, SaveSchemaVersion::Create(2).Value()};
            std::array<std::byte, 2> first{std::byte{1}, std::byte{2}};
            std::array<std::byte, 2> second{std::byte{3}, std::byte{4}};

            SaveRepositoryResult Finish(const Result<SaveRepositoryTicket> &ticket) {
                REQUIRE(ticket.HasValue());
                REQUIRE(store->AdvanceOne());
                auto result = store->Take(ticket.Value());
                REQUIRE(result.HasValue());
                return std::move(result).Value();
            }

            Result<SaveRepositoryTicket> Write(std::span<const SaveRepositoryDirtyCell> cells, std::uint8_t mutation = 1,
                                               CancellationToken stop = {}) {
                return SubmitSaveRepositoryCells(*store, head, CellId<SaveRepositoryMutationId>(mutation), cells, stop);
            }

            SaveRepositoryResult Page() {
                return Finish(store->Submit(head, SaveRepositoryQuery{}));
            }
        };

        TEST_CASE("Dirty cell writes preserve dormant revisions, pin input and replay in canonical order", "[save][repository][cell]") {
            Cells f;
            std::array changes{SaveRepositoryDirtyCell{f.head, f.a, f.first}, SaveRepositoryDirtyCell{f.head, f.b, f.second}};
            const auto admitted = f.Write(changes);
            f.first[0] = std::byte{7};
            const auto published = f.Finish(admitted);
            REQUIRE(published.status == SaveRepositoryStatus::Published);
            f.first[0] = std::byte{1};
            std::ranges::reverse(changes);
            const auto retry = f.Finish(f.Write(changes));
            REQUIRE(retry.status == SaveRepositoryStatus::Published);
            CHECK(retry.head == published.head);
            f.first[0] = std::byte{11};
            CHECK(f.Finish(f.Write(changes)).status == SaveRepositoryStatus::MutationMismatch);
            f.head = published.head;
            const auto page = f.Page();
            REQUIRE(page.records.size() == 2);
            REQUIRE(RestoreSaveRepositoryCell(f.head, f.a, page).Value().canonical.front() == std::byte{1});
            f.first[0] = std::byte{8};
            const std::array dirty{SaveRepositoryDirtyCell{f.head, f.a, f.first}};
            f.head = f.Finish(f.Write(dirty, 2)).head;
            const auto current = f.Page();
            const auto modified = RestoreSaveRepositoryCell(f.head, f.a, current);
            const auto dormant = RestoreSaveRepositoryCell(f.head, f.b, current);
            REQUIRE(modified.HasValue());
            REQUIRE(dormant.HasValue());
            CHECK(modified.Value().revision == f.head.revision);
            CHECK(modified.Value().canonical.front() == std::byte{8});
            CHECK(dormant.Value().revision == published.head.revision);
            CHECK(std::ranges::equal(dormant.Value().canonical, f.second));
            CHECK(RestoreSaveRepositoryCell(f.head, f.b, page).HasError());
        }

        TEST_CASE("Cell keys retain exact partition, dataset, signed coordinates, LOD and layer", "[save][repository][cell]") {
            Cells f;
            const auto keys = SaveRepositoryCellKeysFor(f.scope, f.a.cell).Value();
            CHECK(keys.record.id.ToString() == "d484913c-f78f-6f97-4620-d34c60ce6799");
            CHECK(keys.owner.ToString() == "8c6ee91a-ccdd-2262-27b4-81586d5ef1fc");
            auto other = f.a.cell;
            SECTION("signed coordinate") {
                other.x = 2;
            }
            SECTION("full layer") {
                other.layer = 512;
            }
            SECTION("LOD") {
                ++other.lod;
            }
            SECTION("dataset") {
                other.dataset = CellId<SaveAssetId>(9);
            }
            SECTION("timeline") {
                f.scope.timeline = CellId<SaveTimelineId>(9);
            }
            const auto changed = SaveRepositoryCellKeysFor(f.scope, other).Value();
            CHECK(changed.record != keys.record);
            CHECK(changed.owner != keys.owner);
        }

        TEST_CASE("Invalid dirty cuts fail before a ticket or partial write", "[save][repository][cell]") {
            Cells f;
            std::array changes{SaveRepositoryDirtyCell{f.head, f.a, f.first}, SaveRepositoryDirtyCell{f.head, f.b, f.second}};
            auto &bad = changes.back();
            SECTION("duplicate ownership") {
                bad.baseline = f.a;
            }
            SECTION("reserved layer") {
                bad.baseline.cell.layer = 0xffff;
            }
            SECTION("exhausted head") {
                f.head.revision = std::numeric_limits<std::uint64_t>::max();
                changes.front().captured = bad.captured = f.head;
                REQUIRE(f.Write(changes).HasError());
                CHECK(f.store->Health().outstanding == 0);
                return;
            }
            SECTION("missing baseline") {
                bad.baseline.cookedRevision = 0;
            }
            SECTION("missing schema") {
                bad.baseline.schema = {};
            }
            SECTION("lost dirty evidence") {
                bad.canonical = {};
            }
            SECTION("mixed epochs") {
                ++bad.captured.epoch;
            }
            SECTION("mixed partition") {
                bad.captured.scope.partition = CellId<SavePartitionId>(20);
            }
            SECTION("oversized aggregate") {
                const std::vector<std::byte> bytes(2U * 1024U * 1024U);
                changes.front().canonical = bytes;
                bad.canonical = bytes;
                REQUIRE(f.Write(changes).HasError());
                CHECK(f.store->Health().outstanding == 0);
                return;
            }
            REQUIRE(f.Write(changes).HasError());
            CHECK(f.store->Health().outstanding == 0);
            CHECK(f.store->Health().head == f.head);
        }

        TEST_CASE("Cancelled and fenced cell captures cannot release evidence as committed", "[save][repository][cell]") {
            Cells f;
            const std::array changes{SaveRepositoryDirtyCell{f.head, f.a, f.first}};
            CancellationSource stop;
            const auto ticket = f.Write(changes, 1, stop.Token());
            SECTION("cancelled") {
                stop.RequestCancellation();
            }
            SECTION("new writer") {
                REQUIRE(f.store->Fence(f.head).HasValue());
            }
            const auto result = f.Finish(ticket);
            CHECK(result.commit == SaveOperationCommitOutcome::NotCommitted);
            CHECK(f.store->Health().payloadBytes == 0);
        }

        TEST_CASE("A stale, incompatible or damaged dormant record is never an empty cell", "[save][repository][cell]") {
            Cells f;
            const std::array changes{SaveRepositoryDirtyCell{f.head, f.a, f.first}};
            f.head = f.Finish(f.Write(changes)).head;
            auto page = f.Page();
            REQUIRE(page.records.size() == 1);
            SECTION("changed cooked baseline") {
                ++f.a.cookedRevision;
            }
            SECTION("changed participant schema") {
                f.a.schema = SaveSchemaVersion::Create(3).Value();
            }
            SECTION("wrong cell under colliding key") {
                page.records.front().key = SaveRepositoryCellKeysFor(f.scope, f.b.cell).Value().record;
                f.a = f.b;
            }
            SECTION("corrupt payload") {
                page.records.front().bytes.at(page.records.front().bytes.size() - 33) ^= std::byte{1};
            }
            SECTION("truncated") {
                page.records.front().bytes.resize(9);
            }
            SECTION("missing") {
                page.records.clear();
            }
            SECTION("duplicate key") {
                page.records.push_back(page.records.front());
            }
            SECTION("cursor from a different read cut") {
                page.next = SaveRepositoryCursor{f.head, page.records.back().key};
                ++page.next->head.revision;
            }
            SECTION("cursor skips past an unrelated key") {
                page.next = SaveRepositoryCursor{f.head, SaveRepositoryCellKeysFor(f.scope, f.b.cell).Value().record};
            }
            SECTION("read result masquerading as a write receipt") {
                page.commit = SaveOperationCommitOutcome::Committed;
            }
            SECTION("wrong result kind") {
                page.status = SaveRepositoryStatus::Published;
            }
            CHECK(RestoreSaveRepositoryCell(f.head, f.a, page).HasError());
        }

        TEST_CASE("Cross-cell fixups require pinned ownership and exact activation, never stale incarnations", "[save][repository][cell]") {
            Cells f;
            const auto owner = SaveRepositoryCellKeysFor(f.scope, f.a.cell).Value().owner;
            const auto next = SaveRepositoryCellKeysFor(f.scope, f.b.cell).Value().owner;
            const SaveRepositoryCellReference reference{f.scope, {CellId<PersistentEntityId>(10), 3}};
            const std::array rows{SavePersistentEntityRecord{reference.target.identity, 3, owner}};
            const auto initial = SavePersistentEntitySnapshot::Create(f.head, rows).Value();
            const SaveRepositoryCellActivation active{f.head, f.a.cell};
            const auto dormant = ResolveSaveRepositoryCellReference(initial, f.head, reference);
            REQUIRE(dormant.HasValue());
            CHECK(dormant.Value().owner == owner);
            CHECK_FALSE(dormant.Value().resolved);
            const auto ready = ResolveSaveRepositoryCellReference(initial, f.head, reference, active);
            REQUIRE(ready.HasValue());
            REQUIRE(ready.Value().resolved);
            CHECK(ready.Value().resolved->incarnation == 3);
            auto foreign = reference;
            foreign.scope.partition = CellId<SavePartitionId>(11);
            CHECK(ResolveSaveRepositoryCellReference(initial, f.head, foreign, active).HasError());
            const std::array transfer{SavePersistentEntityChange{SaveEntityAction::Transfer, reference.target.identity, 3, owner,
                                                                 SaveEntityDestination{f.scope, next}}};
            const auto moved = initial.Apply(f.head, transfer).Value();
            CHECK(ResolveSaveRepositoryCellReference(moved, f.head, reference).HasError());
            CHECK(ResolveSaveRepositoryCellReference(moved, moved.Head(), reference, active).HasError());
            const auto deferred =
                ResolveSaveRepositoryCellReference(moved, moved.Head(), reference, SaveRepositoryCellActivation{moved.Head(), f.a.cell});
            REQUIRE(deferred.HasValue());
            CHECK_FALSE(deferred.Value().resolved);
            CHECK(deferred.Value().owner == next);
            const std::array removed{SavePersistentEntityChange{SaveEntityAction::Delete, reference.target.identity, 3, next}};
            const auto deleted = moved.Apply(moved.Head(), removed).Value();
            CHECK(ResolveSaveRepositoryCellReference(deleted, deleted.Head(), reference).HasError());
            const std::array respawn{SavePersistentEntityRecord{reference.target.identity, 4, owner}};
            const auto replaced = SavePersistentEntitySnapshot::Create(f.head, respawn).Value();
            CHECK(ResolveSaveRepositoryCellReference(replaced, f.head, reference, active).HasError());
        }
    }  // namespace
}  // namespace Horo::Runtime
