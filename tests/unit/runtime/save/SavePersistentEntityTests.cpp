#include "Horo/Runtime/Save/SavePersistentEntity.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <utility>

namespace Horo::Runtime {
    namespace {
        template <class T> T Id(const std::uint8_t suffix) {
            SaveIdentityDetail::Bytes bytes{};
            bytes.back() = suffix;
            return T::FromBytes(bytes).Value();
        }

        using Snapshot = SavePersistentEntitySnapshot;
        using Row = SavePersistentEntityRecord;
        using Change = SavePersistentEntityChange;
        using enum SaveEntityAction;

        struct Partition final {
            SaveRepositoryHead head{{Id<ProductStorageId>(1), Id<EnvironmentStorageId>(2), Id<ServerStorageOwnerId>(3), Id<SaveWorldId>(4),
                                     Id<SavePartitionId>(5), Id<SaveTimelineId>(6)},
                                    1,
                                    1};
            PersistentEntityId item = Id<PersistentEntityId>(7);
            PersistentEntityId chest = Id<PersistentEntityId>(8);
            SaveEntityOwnerId cell = Id<SaveEntityOwnerId>(9);
            SaveEntityOwnerId player = Id<SaveEntityOwnerId>(10);
            SaveEntityDestination ground{head.scope, cell};
            SaveEntityDestination inventory{head.scope, player};
            Change pickup{Transfer, item, 1, cell, inventory};
            Change remove{Delete, item, 1, cell, {}};
            Change respawn{Respawn, item, 1, {}, ground};
            Change spawn{Create, item, 0, {}, ground};
        };

        TEST_CASE("Detached entity cuts validate the complete scope, identities and deletion evidence", "[save][persistent-entity]") {
            const Partition p;
            CHECK(Snapshot::Create({}).HasError());
            CHECK(Snapshot::Create(p.head, {}, {.maximumChanges = 0}).HasError());
            CHECK(Snapshot::Create(p.head, {}, {.maximumRecords = 65'537}).HasError());
            const std::array rows{Row{p.chest, 3, {}}, Row{p.item, 1, p.cell}};
            const auto admitted = Snapshot::Create(p.head, rows);
            REQUIRE(admitted.HasValue());
            CHECK(admitted.Value().Records().front() == rows.back());
            CHECK(admitted.Value().Find(p.chest) == rows.front());
            CHECK_FALSE(admitted.Value().Find(Id<PersistentEntityId>(99)));
            for (const auto invalid : {Row{{}, 1, p.cell}, Row{p.item, 0, {}}, Row{p.item, 1, SaveEntityOwnerId{}}})
                CHECK(Snapshot::Create(p.head, std::array{invalid}).HasError());
            const auto collision = Snapshot::Create(p.head, std::array{rows.back(), Row{p.item, 2, {}}});
            REQUIRE(collision.HasError());
            CHECK(collision.ErrorValue().code.Value() == SaveErrors::IdentityDuplicate.code.Value());
            CHECK(Snapshot::Create(p.head, rows, {.maximumRecords = 1}).HasError());
        }

        TEST_CASE("Transfers keep one owner per incarnation and reject stale writers, including owner ABA", "[save][persistent-entity]") {
            const Partition p;
            const auto empty = Snapshot::Create(p.head).Value();
            const auto first = empty.Apply(p.head, std::array{p.spawn}).Value();
            CHECK(empty.Records().empty());
            const auto moved = first.Apply(first.Head(), std::array{p.pickup});
            REQUIRE(moved.HasValue());
            const auto &current = moved.Value();
            REQUIRE(current.Records().size() == 1);
            CHECK(current.Records().front() == Row{p.item, 1, p.player});
            CHECK(first.Find(p.item)->owner == p.cell);
            CHECK(current.Head().revision == first.Head().revision + 1);
            CHECK(current.Apply(current.Head(), std::array{p.remove}).HasError());
            const auto returned = current.Apply(current.Head(), std::array{Change{Transfer, p.item, 1, p.player, p.ground}}).Value();
            CHECK(returned.Apply(first.Head(), std::array{p.pickup}).HasError());
            auto successor = returned.Head();
            ++successor.epoch;
            const auto handoff = Snapshot::Create(successor, returned.Records()).Value();
            const auto stale = handoff.Apply(returned.Head(), std::array{p.pickup});
            REQUIRE(stale.HasError());
            CHECK(stale.ErrorValue().code.Value() == SaveErrors::GenerationStale.code.Value());
            CHECK(handoff.Apply(successor, std::array{p.pickup}).HasValue());
        }

        TEST_CASE("Tombstones survive handoff and require an explicit next-incarnation respawn", "[save][persistent-entity]") {
            const Partition p;
            const auto live = Snapshot::Create(p.head, std::array{Row{p.item, 1, p.cell}}).Value();
            const auto deleted = live.Apply(p.head, std::array{p.remove}).Value();
            REQUIRE(deleted.Find(p.item));
            CHECK_FALSE(deleted.Find(p.item)->owner);
            CHECK(deleted.Find(p.item)->generation == 1);
            for (const auto &change : {p.pickup, p.spawn, p.remove, p.respawn})
                CHECK(deleted.Apply(deleted.Head(), std::array{change}).HasError());
            auto next = deleted.Head();
            ++next.epoch;
            const auto reopened = Snapshot::Create(next, deleted.Records(), {.allowRespawn = true}).Value();
            CHECK(reopened.Apply(next, std::array{p.spawn}).HasError());
            const auto reborn = reopened.Apply(next, std::array{p.respawn});
            REQUIRE(reborn.HasValue());
            CHECK(reborn.Value().Find(p.item) == Row{p.item, 2, p.cell});
            for (const auto &change : {p.pickup, p.remove, p.respawn})
                CHECK(reborn.Value().Apply(reborn.Value().Head(), std::array{change}).HasError());
        }

        TEST_CASE("One conflicting change rejects the complete batch without publishing staged moves", "[save][persistent-entity]") {
            const Partition p;
            const std::array rows{Row{p.item, 1, p.cell}, Row{p.chest, 2, p.cell}};
            const auto prior = Snapshot::Create(p.head, rows).Value();
            for (const auto &conflict : {p.remove, p.pickup, Change{Create, p.chest, 0, {}, p.inventory},
                                         Change{Delete, p.chest, 1, p.cell, {}}, Change{Transfer, p.chest, 2, p.player, p.ground}}) {
                const auto failed = prior.Apply(p.head, std::array{p.pickup, conflict});
                REQUIRE(failed.HasError());
                CHECK(std::ranges::equal(prior.Records(), rows));
                CHECK(prior.Head() == p.head);
            }
            const Change deleted{Delete, p.chest, 2, p.cell, {}};
            const auto forward = prior.Apply(p.head, std::array{p.pickup, deleted});
            const auto reverse = prior.Apply(p.head, std::array{deleted, p.pickup});
            REQUIRE(forward.HasValue());
            REQUIRE(reverse.HasValue());
            CHECK(std::ranges::equal(forward.Value().Records(), reverse.Value().Records()));
            CHECK(forward.Value().Find(p.item)->owner == p.player);
            CHECK_FALSE(forward.Value().Find(p.chest)->owner);
        }

        TEST_CASE("An owner transfer cannot silently cross a partition or timeline", "[save][persistent-entity]") {
            const Partition p;
            const auto prior = Snapshot::Create(p.head, std::array{Row{p.item, 1, p.cell}}).Value();
            auto other = p.head;
            SECTION("Partition") {
                other.scope.partition = Id<SavePartitionId>(99);
            }
            SECTION("Timeline") {
                other.scope.timeline = Id<SaveTimelineId>(99);
            }
            SECTION("World") {
                other.scope.world = Id<SaveWorldId>(99);
            }
            SECTION("Server") {
                other.scope.owner = Id<ServerStorageOwnerId>(99);
            }
            SECTION("Environment") {
                other.scope.environment = Id<EnvironmentStorageId>(99);
            }
            SECTION("Product") {
                other.scope.product = Id<ProductStorageId>(99);
            }
            auto crossed = p.pickup;
            crossed.destination->scope = other.scope;
            CHECK(prior.Apply(p.head, std::array{crossed}).HasError());
            CHECK(prior.Apply(other, std::array{p.pickup}).HasError());
            CHECK(prior.Find(p.item)->owner == p.cell);
        }

        TEST_CASE("Malformed ownership requests and consumed snapshots cannot mint an authority", "[save][persistent-entity]") {
            const Partition p;
            auto cut = Snapshot::Create(p.head, std::array{Row{p.item, 1, p.cell}}).Value();
            const auto reader = cut;
            const auto owner = std::move(cut);
            CHECK_FALSE(cut.Head().IsValid());
            CHECK(cut.Apply(p.head, std::array{p.spawn}).HasError());
            CHECK(owner.Apply(p.head, {}).HasError());
            const std::array invalid{Change{Invalid, p.item, 1, p.cell, p.inventory},
                                     Change{static_cast<SaveEntityAction>(255), p.item, 1, p.cell, p.inventory},
                                     Change{Transfer, p.item, 1, p.cell, {}},
                                     Change{Transfer, p.item, 1, p.cell, p.ground},
                                     Change{Transfer, p.item, 1, {}, p.inventory},
                                     Change{Delete, p.item, 1, p.cell, p.inventory},
                                     Change{Create, p.chest, 1, {}, p.inventory},
                                     Change{Create, p.chest, 0, p.cell, p.inventory},
                                     Change{Create, p.chest, 0, {}, SaveEntityDestination{p.head.scope, {}}},
                                     Change{Respawn, p.chest, 0, {}, p.inventory},
                                     Change{Create, {}, 0, {}, p.inventory}};
            for (const auto &change : invalid) {
                CAPTURE(change.action);
                CHECK(owner.Apply(p.head, std::array{change}).HasError());
            }
            REQUIRE(owner.Apply(p.head, std::array{p.pickup}).HasValue());
            CHECK(reader.Find(p.item)->owner == p.cell);
        }

        TEST_CASE("An atomic respawn and deletion exchange one tombstone without an order-dependent rejection",
                  "[save][persistent-entity]") {
            const Partition p;
            const std::array rows{Row{p.item, 1, p.cell}, Row{p.chest, 4, {}}};
            const auto prior = Snapshot::Create(p.head, rows, {.maximumRecords = 2, .maximumTombstones = 1, .allowRespawn = true}).Value();
            const Change respawn{Respawn, p.chest, 4, {}, p.inventory};
            for (const auto &changes : {std::array{p.remove, respawn}, std::array{respawn, p.remove}}) {
                const auto next = prior.Apply(p.head, changes);
                REQUIRE(next.HasValue());
                CHECK(next.Value().Find(p.item) == Row{p.item, 1, {}});
                CHECK(next.Value().Find(p.chest) == Row{p.chest, 5, p.player});
                CHECK(next.Value().Head().revision == p.head.revision + 1);
            }
            CHECK(std::ranges::equal(prior.Records(), rows));
        }

        TEST_CASE("Entity budgets never evict a tombstone or wrap a head or incarnation", "[save][persistent-entity]") {
            const Partition p;
            const auto maximum = std::numeric_limits<std::uint64_t>::max();
            const std::array rows{Row{p.item, 1, p.cell}, Row{p.chest, maximum, {}}};
            const auto prior =
                Snapshot::Create(p.head, rows, {.maximumRecords = 2, .maximumTombstones = 1, .maximumChanges = 1, .allowRespawn = true})
                    .Value();
            const auto exhausted = prior.Apply(p.head, std::array{p.remove});
            REQUIRE(exhausted.HasError());
            CHECK(exhausted.ErrorValue().code.Value() == SaveErrors::LifecycleCapacityExceeded.code.Value());
            CHECK(prior.Apply(p.head, std::array{Change{Respawn, p.chest, maximum, {}, p.inventory}}).HasError());
            CHECK(prior.Apply(p.head, std::array{Change{Create, Id<PersistentEntityId>(20), 0, {}, p.inventory}}).HasError());
            CHECK(prior.Apply(p.head, std::array{p.pickup, p.remove}).HasError());
            CHECK(prior.Apply(p.head, std::array{p.pickup}).HasValue());
            CHECK(std::ranges::equal(prior.Records(), rows));
            auto terminal = p.head;
            terminal.revision = maximum;
            const auto stopped = Snapshot::Create(terminal, rows).Value();
            CHECK(stopped.Apply(terminal, std::array{p.pickup}).HasError());
        }
    }  // namespace
}  // namespace Horo::Runtime
