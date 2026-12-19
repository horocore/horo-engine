#include "AllocationProbe.h"
#include "Horo/Audio/AudioRoomTopology.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Audio {
    namespace {
        struct RoomFixture final {
            AudioRuntimeId owner = AudioRuntimeId::Create(12).Value();
            AudioSceneContextHandle scene{owner, 3, 5};
            AudioRoomTopology model{owner, scene.slot};
            AudioRoomId a = AudioRoomId::Create(1).Value();
            AudioRoomId b = AudioRoomId::Create(2).Value();
            AudioRoomId c = AudioRoomId::Create(3).Value();
            std::array<AudioRoom, 3> rooms{{{c, 1}, {a, 1}, {b, -1}}};
            std::array<AudioPortal, 4> portals{{{AudioPortalId::Create(1).Value(), a, b, 5000, 5000},
                                                {AudioPortalId::Create(2).Value(), b, c, 10000, 5000},
                                                {AudioPortalId::Create(3).Value(), c, a, 625},
                                                {AudioPortalId::Create(4).Value(), a, c, 0}}};
            AudioRoomUpdate update{scene, 1, rooms, portals};
            AudioAcousticQueryInput query{.source = {owner, 1, 7}, .listener = {owner, 2, 1}, .controlUpdate = 9};
            AudioRoomObservation observation{scene, 1, 9, query.source, query.listener, {&a, 1}, {&c, 1}};
        };
    }  // namespace

    TEST_CASE("Room paths select strongest passive coupling and change only after publication", "[audio][rooms]") {
        RoomFixture f;
        REQUIRE(f.model.Update(f.update) == AudioRoomStatus::Ok);
        REQUIRE(f.model.Resolve(f.query, f.observation).transmission == 0.125);
        std::swap(f.observation.sourceRooms, f.observation.listenerRooms);
        REQUIRE(f.model.Resolve(f.query, f.observation).transmission == 0.125);
        f.portals[0].openness = 0;
        REQUIRE(f.model.Resolve(f.query, f.observation).transmission == 0.125);
        ++f.update.revision;
        REQUIRE(f.model.Update(f.update) == AudioRoomStatus::Ok);
        REQUIRE_FALSE(f.model.IsCurrent(f.scene, 1));
        REQUIRE(f.model.Resolve(f.query, f.observation).status == AudioRoomStatus::StaleRevision);
        ++f.observation.revision;
        REQUIRE(f.model.Resolve(f.query, f.observation).transmission == 0.0625);
        f.portals[3].openness = 7500;
        std::ranges::reverse(f.rooms);
        std::ranges::reverse(f.portals);
        f.update.revision = f.observation.revision = 3;
        REQUIRE(f.model.Update(f.update) == AudioRoomStatus::Ok);
        REQUIRE(f.model.Resolve(f.query, f.observation).transmission == 0.75);
        f.update.revision = f.observation.revision = 4;
        f.update.portals = {};
        REQUIRE(f.model.Update(f.update) == AudioRoomStatus::Ok);
        const auto disconnected = f.model.Resolve(f.query, f.observation);
        REQUIRE(disconnected.status == AudioRoomStatus::Ok);
        REQUIRE(disconnected.transmission == 0.0);
    }

    TEST_CASE("Room association validates exact subjects and resolves overlaps independent of extraction order", "[audio][rooms]") {
        RoomFixture f;
        REQUIRE(f.model.Update(f.update) == AudioRoomStatus::Ok);
        std::array overlap{f.c, f.a, f.b};
        f.observation.sourceRooms = overlap;
        REQUIRE(f.model.Resolve(f.query, f.observation).sourceRoom == f.a);
        std::ranges::reverse(overlap);
        f.observation.listenerRooms = overlap;
        const auto shared = f.model.Resolve(f.query, f.observation);
        REQUIRE(shared.sourceRoom == f.a);
        REQUIRE(shared.listenerRoom == f.a);
        REQUIRE(shared.transmission == 1.0);
        f.observation.listenerRooms = {};
        const auto outside = f.model.Resolve(f.query, f.observation);
        REQUIRE(outside.status == AudioRoomStatus::Outside);
        REQUIRE(outside.sourceRoom == f.a);
        REQUIRE_FALSE(outside.transmission);
        f.rooms[2].priority = 2;
        f.update.revision = f.observation.revision = 2;
        REQUIRE(f.model.Update(f.update) == AudioRoomStatus::Ok);
        REQUIRE(f.model.Resolve(f.query, f.observation).sourceRoom == f.b);
        auto expected = AudioRoomStatus::StaleObservation;
        SECTION("reused source slot") {
            ++f.query.source.generation;
        }
        SECTION("retired listener") {
            ++f.observation.listener.generation;
        }
        SECTION("wrong runtime") {
            f.query.source.owner = f.observation.source.owner = AudioRuntimeId::Create(99).Value();
        }
        SECTION("old membership") {
            --f.observation.controlUpdate;
        }
        SECTION("duplicate membership") {
            overlap.back() = overlap.front();
            expected = AudioRoomStatus::InvalidRoom;
        }
        SECTION("unknown membership") {
            overlap.back() = AudioRoomId::Create(8).Value();
            expected = AudioRoomStatus::InvalidRoom;
        }
        const auto rejected = f.model.Resolve(f.query, f.observation);
        REQUIRE(rejected.status == expected);
        REQUIRE_FALSE(rejected.transmission);
    }

    TEST_CASE("Malformed room updates preserve the previous model and revision", "[audio][rooms]") {
        RoomFixture f;
        REQUIRE(f.model.Update(f.update) == AudioRoomStatus::Ok);
        ++f.update.revision;
        auto expected = AudioRoomStatus::InvalidPortal;
        SECTION("zero room") {
            f.rooms[2].id = {};
            expected = AudioRoomStatus::InvalidRoom;
        }
        SECTION("duplicate room") {
            f.rooms[2].id = f.a;
            expected = AudioRoomStatus::InvalidRoom;
        }
        SECTION("duplicate portal") {
            f.portals[3].id = f.portals[0].id;
        }
        SECTION("empty portal") {
            f.portals[1].id = {};
        }
        SECTION("self loop") {
            f.portals[0].second = f.a;
        }
        SECTION("dangling closed door") {
            f.portals[3].first = AudioRoomId::Create(99).Value();
        }
        SECTION("excess openness") {
            f.portals[0].openness = 10001;
        }
        SECTION("excess transmission") {
            f.portals[2].transmission = 10001;
        }
        SECTION("replayed revision") {
            --f.update.revision;
            expected = AudioRoomStatus::StaleRevision;
        }
        SECTION("foreign scene slot") {
            ++f.update.scene.slot;
            expected = AudioRoomStatus::StaleScene;
        }
        REQUIRE(f.model.Update(f.update) == expected);
        REQUIRE(f.model.IsCurrent(f.scene, 1));
        REQUIRE(f.model.Resolve(f.query, f.observation).transmission == 0.125);
    }

    TEST_CASE("Removing all rooms and reusing their identities does not revive old portal paths", "[audio][rooms]") {
        RoomFixture f;
        AudioRoomSnapshot snapshot;
        REQUIRE(f.model.Update(f.update, snapshot) == AudioRoomStatus::Ok);
        REQUIRE(snapshot.roomCount == f.rooms.size());
        REQUIRE(snapshot.portalCount == f.portals.size());
        REQUIRE(f.model.ContainsRoom(f.scene, 1, f.a));
        REQUIRE(f.model.Resolve(f.query, f.observation).transmission == 0.125);

        REQUIRE(f.model.Update({f.scene, 2, {}, {}}, snapshot) == AudioRoomStatus::Ok);
        CHECK(snapshot.revision == 2);
        CHECK(snapshot.roomCount == 0);
        CHECK(snapshot.portalCount == 0);
        CHECK_FALSE(f.model.ContainsRoom(f.scene, 2, f.a));
        CHECK(f.model.Resolve(f.query, f.observation).status == AudioRoomStatus::StaleRevision);
        auto empty = f.observation;
        empty.revision = 2;
        CHECK(f.model.Resolve(f.query, empty).status == AudioRoomStatus::InvalidRoom);
        empty.sourceRooms = {};
        empty.listenerRooms = {};
        const auto outside = f.model.Resolve(f.query, empty);
        CHECK(outside.status == AudioRoomStatus::Outside);
        CHECK_FALSE(outside.transmission);

        REQUIRE(f.model.Update({f.scene, 3, f.rooms, {}}, snapshot) == AudioRoomStatus::Ok);
        CHECK(snapshot.roomCount == f.rooms.size());
        CHECK(snapshot.portalCount == 0);
        CHECK_FALSE(f.model.ContainsRoom(f.scene, 1, f.a));
        CHECK(f.model.ContainsRoom(f.scene, 3, f.a));
        CHECK(f.model.Resolve(f.query, f.observation).status == AudioRoomStatus::StaleRevision);
        f.observation.revision = 3;
        const auto disconnected = f.model.Resolve(f.query, f.observation);
        CHECK(disconnected.status == AudioRoomStatus::Ok);
        CHECK(disconnected.transmission == 0.0);
    }

    TEST_CASE("Retired scenes cannot publish or resolve old room data after slot reuse", "[audio][rooms]") {
        RoomFixture f;
        REQUIRE(f.model.Update(f.update) == AudioRoomStatus::Ok);
        auto next = f.update;
        ++next.scene.generation;
        REQUIRE(f.model.Update(next) == AudioRoomStatus::StaleScene);
        REQUIRE_FALSE(f.model.Retire(next.scene));
        REQUIRE(f.model.Retire(f.scene));
        REQUIRE_FALSE(f.model.Retire(f.scene));
        REQUIRE_FALSE(f.model.IsCurrent(f.scene, 1));
        REQUIRE(f.model.Resolve(f.query, f.observation).status == AudioRoomStatus::StaleScene);
        f.update.revision = std::numeric_limits<std::uint64_t>::max();
        REQUIRE(f.model.Update(f.update) == AudioRoomStatus::StaleScene);
        REQUIRE(f.model.Update(next) == AudioRoomStatus::Ok);
        CHECK_FALSE(f.model.ContainsRoom(f.scene, next.revision, f.a));
        CHECK(f.model.ContainsRoom(next.scene, next.revision, f.a));
        REQUIRE_FALSE(f.model.IsCurrent(f.scene, 1));
        REQUIRE(f.model.Resolve(f.query, f.observation).status == AudioRoomStatus::StaleScene);
        f.observation.scene = next.scene;
        REQUIRE(f.model.Resolve(f.query, f.observation).transmission == 0.125);
    }

    TEST_CASE("Room and portal capacities bound control work before validation or allocation", "[audio][rooms]") {
        RoomFixture f;
        std::array<AudioRoom, MaximumAudioRooms + 1> rooms{};
        std::array<AudioPortal, MaximumAudioPortals + 1> portals{};
        std::array<AudioRoomId, MaximumAudioRooms + 1> memberships{};
        for (std::size_t i = 0; i < MaximumAudioRooms; ++i)
            rooms[i].id = memberships[i] = AudioRoomId::Create(i + 1).Value();
        for (std::size_t i = 0; i < MaximumAudioPortals; ++i) {
            const auto start = i % (MaximumAudioRooms - 1);
            portals[i] = {AudioPortalId::Create(i + 1).Value(), rooms[start].id, rooms[start + 1].id, 1, 1};
        }
        f.update.rooms = rooms;
        REQUIRE(f.model.Update(f.update) == AudioRoomStatus::Capacity);
        f.update.rooms = std::span(rooms).first(MaximumAudioRooms);
        f.update.portals = portals;
        REQUIRE(f.model.Update(f.update) == AudioRoomStatus::Capacity);
        f.update.portals = std::span(portals).first(MaximumAudioPortals);
        f.observation.sourceRooms = std::span(memberships).first(MaximumAudioRooms);
        f.observation.listenerRooms = f.observation.sourceRooms.last(1);
        const auto allocations = Tests::AllocationProbe::Count();
        const auto frees = Tests::AllocationProbe::FreeCount();
        const auto applied = f.model.Update(f.update);
        const auto path = f.model.Resolve(f.query, f.observation);
        const auto allocated = Tests::AllocationProbe::Count() - allocations;
        const auto freed = Tests::AllocationProbe::FreeCount() - frees;
        REQUIRE(applied == AudioRoomStatus::Ok);
        REQUIRE(allocated == 0);
        REQUIRE(freed == 0);
        REQUIRE(path.transmission);
        REQUIRE(*path.transmission > 0);
        f.observation.sourceRooms = memberships;
        REQUIRE(f.model.Resolve(f.query, f.observation).status == AudioRoomStatus::Capacity);
    }
}  // namespace Horo::Audio
