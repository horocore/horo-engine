#include "Horo/Network/SpatialInterest.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <random>
#include <vector>

namespace Horo::Network {
    namespace {
        using Position = Math::WorldCoordinate64;

        struct SpatialFixture {
            InterestQuery query{NetworkSessionGeneration::Create(1).Value(), ReplicationAuthorityEpoch::Create(2).Value(),
                                NetworkPeerId::Create(3).Value(), 9, 10};
            std::array<NetworkObjectId, 16> scratch{};

            NetworkObjectId Object(const std::uint64_t slot) const {
                return NetworkObjectId::Create(query.authority, slot, 1).Value();
            }

            SpatialInterestIndex Build(std::span<SpatialInterestPoint> points) const {
                return SpatialInterestIndex::Build({query.session, query.authority, query.generation, query.tick}, {4096}, points).Value();
            }

            InterestResult Run(InterestProviders &providers, const SpatialInterest &projection, const std::uint32_t visits = 100,
                               const std::uint32_t candidates = 16) {
                REQUIRE(providers.Register(1, query, projection) == InterestStatus::Complete);
                return providers.Query(query, {visits}, {candidates}, scratch);
            }
        };
    }  // namespace

    TEST_CASE_METHOD(SpatialFixture, "Spatial entry and hysteretic exit use exact three-dimensional millimetres", "[network][spatial]") {
        std::array points{SpatialInterestPoint{Object(1), Position::FromMillimeters(3, -4, 0)},
                          SpatialInterestPoint{Object(2), Position::FromMillimeters(3, -4, 1)},
                          SpatialInterestPoint{Object(3), Position::FromMillimeters(0, 0, 7)},
                          SpatialInterestPoint{Object(4), Position::FromMillimeters(0, 0, -8)}};
        const auto index = Build(points);
        auto previous = query;
        --previous.tick;
        const std::array members{Object(3), Object(4)};
        const auto projection = SpatialInterest::Create(index, query.recipient, {}, {5, 7}, {previous, members}).Value();
        InterestProviders providers;
        const auto result = Run(providers, projection);
        REQUIRE(result.status == InterestStatus::Complete);
        CHECK(std::ranges::equal(result.objects, std::array{Object(1), Object(3)}));
        InterestProviders moved;
        const auto shifted =
            SpatialInterest::Create(index, query.recipient, Position::FromMillimeters(0, 0, -1), {5, 7}, {previous, members}).Value();
        const auto after = Run(moved, shifted);
        REQUIRE(after.status == InterestStatus::Complete);
        CHECK(std::ranges::equal(after.objects, std::array{Object(4)}));
    }

    TEST_CASE_METHOD(SpatialFixture, "Spatial teleports prune distant positions without depending on origin or insertion order",
                     "[network][spatial]") {
        constexpr auto low = std::numeric_limits<std::int64_t>::min();
        constexpr auto high = std::numeric_limits<std::int64_t>::max();
        std::vector<SpatialInterestPoint> points;
        for (std::uint64_t i = 1; i < 2048; ++i)
            points.emplace_back(Object(i), Position::FromMillimeters(0, static_cast<std::int64_t>(i) * 100, 0));
        points.emplace_back(Object(2048), Position::FromMillimeters(0, low, 0));
        points.emplace_back(Object(2049), Position::FromMillimeters(0, high, 0));
        for (int pass = 0; pass < 2; ++pass) {
            std::ranges::reverse(points);
            const auto index = Build(points);
            for (const auto target : {low, high}) {
                const auto viewer = Position::FromMillimeters(0, target, 0);
                const auto projection = SpatialInterest::Create(index, query.recipient, viewer, {1, 2}).Value();
                InterestProviders providers;
                const auto result = Run(providers, projection, 16);
                REQUIRE(result.status == InterestStatus::Complete);
                REQUIRE(result.objects.size() == 1);
                CHECK(result.objects.front() == Object(target == low ? 2048 : 2049));
                CHECK(result.costs.front().visits <= 16u);
            }
        }
    }

    TEST_CASE_METHOD(SpatialFixture, "A wide exit radius cannot exhaust the visit budget without prior spatial membership",
                     "[network][spatial]") {
        std::vector<SpatialInterestPoint> points;
        for (std::int64_t i = 0; i <= 2048; ++i)
            points.emplace_back(Object(static_cast<std::uint64_t>(i + 1)), Position::FromMillimeters(i * 100, 0, 0));
        const auto index = Build(points);
        for (const auto x : {-1, 204'801}) {
            const auto viewer = Position::FromMillimeters(x, 0, 0);
            const auto projection = SpatialInterest::Create(index, query.recipient, viewer, {1, 1'000'000}).Value();
            InterestProviders providers;
            const auto result = Run(providers, projection, 16);
            REQUIRE(result.status == InterestStatus::Complete);
            CHECK(std::ranges::equal(result.objects, std::array{Object(x < 0 ? 1 : 2049)}));
            CHECK(result.costs.front().visits <= 16u);
        }
    }

    TEST_CASE_METHOD(SpatialFixture, "Spatial teleport skips distant coincident subtrees without losing a nearby object",
                     "[network][spatial]") {
        std::vector<SpatialInterestPoint> points;
        for (std::uint64_t id = 1; id <= 2048; ++id)
            points.emplace_back(Object(id), Position{});
        const auto viewer = Position::FromMillimeters(0, 1'000'000, 0);
        points.emplace_back(Object(2049), viewer);
        // Keep the viewer on the root split plane while the old cluster is far away on another axis.
        points.emplace_back(Object(2050), Position::FromMillimeters(4'000'000, 0, 0));
        auto previous = query;
        --previous.tick;
        const std::array members{Object(1)};
        for (int pass = 0; pass < 2; ++pass) {
            std::ranges::reverse(points);
            const auto index = Build(points);
            const auto projection = SpatialInterest::Create(index, query.recipient, viewer, {1, 2}, {previous, members}).Value();
            InterestProviders providers;
            const auto result = Run(providers, projection, 32);
            REQUIRE(result.status == InterestStatus::Complete);
            CHECK(std::ranges::equal(result.objects, std::array{Object(2049)}));
            CHECK(result.costs.front().visits <= 32u);
        }
    }

    TEST_CASE_METHOD(SpatialFixture, "A coincident cluster at the exit radius keeps only exact prior members", "[network][spatial]") {
        std::array points{SpatialInterestPoint{Object(1), {}}, SpatialInterestPoint{Object(2), {}}, SpatialInterestPoint{Object(3), {}}};
        const auto index = Build(points);
        auto previous = query;
        --previous.tick;
        const std::array members{Object(1), Object(3)};
        const auto viewer = Position::FromMillimeters(0, 0, 2);
        const auto projection = SpatialInterest::Create(index, query.recipient, viewer, {1, 2}, {previous, members}).Value();
        InterestProviders providers;
        const auto result = Run(providers, projection);
        REQUIRE(result.status == InterestStatus::Complete);
        CHECK(std::ranges::equal(result.objects, members));
    }

    TEST_CASE_METHOD(SpatialFixture, "Sparse exit membership avoids scanning a coincident cluster", "[network][spatial]") {
        std::vector<SpatialInterestPoint> points;
        points.emplace_back(Object(1).NextGeneration().Value(), Position{});
        for (std::uint64_t id = 2; id <= 2048; ++id)
            points.emplace_back(Object(id), Position{});
        auto previous = query;
        --previous.tick;
        const std::array members{Object(1), Object(2048)};
        const auto viewer = Position::FromMillimeters(0, 0, 2);
        for (int pass = 0; pass < 2; ++pass) {
            std::ranges::reverse(points);
            const auto index = Build(points);
            const auto projection = SpatialInterest::Create(index, query.recipient, viewer, {1, 2}, {previous, members}).Value();
            InterestProviders providers;
            const auto result = Run(providers, projection, 32);
            REQUIRE(result.status == InterestStatus::Complete);
            CHECK(std::ranges::equal(result.objects, std::array{Object(2048)}));
            CHECK(result.costs.front().visits <= 32u);

            const auto limited = providers.Query(query, {4}, {16}, scratch);
            CHECK(limited.status == InterestStatus::WorkLimit);
            CHECK(limited.costs.front().visits == 4u);
            CHECK(limited.objects.empty());
        }
    }

    TEST_CASE_METHOD(SpatialFixture, "Dense spatial saturation never publishes a partial neighbourhood or steals a peer budget",
                     "[network][spatial]") {
        std::vector<SpatialInterestPoint> points;
        for (std::uint64_t i = 1; i <= 16; ++i)
            points.emplace_back(Object(i), Position{});
        const auto index = Build(points);
        const auto projection = SpatialInterest::Create(index, query.recipient, {}, {1, 2}).Value();
        InterestProviders saturated;
        const auto work = Run(saturated, projection, 3);
        REQUIRE(work.status == InterestStatus::WorkLimit);
        CHECK(work.objects.empty());
        CHECK(work.costs.front().visits == 3u);
        CHECK(work.costs.front().candidates == 3u);
        const auto overflow = saturated.Query(query, {16}, {2}, scratch);
        REQUIRE(overflow.status == InterestStatus::CandidateLimit);
        CHECK(overflow.objects.empty());

        query.recipient = NetworkPeerId::Create(4).Value();
        const auto other = SpatialInterest::Create(index, query.recipient, {}, {1, 2}).Value();
        InterestProviders independent;
        const auto complete = Run(independent, other, 16);
        REQUIRE(complete.status == InterestStatus::Complete);
        REQUIRE(complete.objects.size() == points.size());
        for (std::size_t i = 0; i < points.size(); ++i)
            CHECK(complete.objects[i] == Object(i + 1));
    }

    TEST_CASE_METHOD(SpatialFixture, "Spatial residency cannot cross peer, world or object generations", "[network][spatial]") {
        std::array points{SpatialInterestPoint{Object(1).NextGeneration().Value(), Position::FromMillimeters(0, 0, 6)}};
        auto previous = query;
        --previous.tick;
        const std::array members{Object(1)};
        const auto index = Build(points);
        const auto projection = SpatialInterest::Create(index, query.recipient, {}, {5, 7}, {previous, members}).Value();
        InterestProviders providers;
        const auto result = Run(providers, projection);
        REQUIRE(result.status == InterestStatus::Complete);
        CHECK(result.objects.empty());
        auto other = query;
        ++other.generation;
        CHECK(providers.Query(other, {10}, {16}, scratch).status == InterestStatus::Stale);
        CHECK(SpatialInterest::Create(index, query.recipient, {}, {5, 7}, {query, members}).HasError());
        CHECK(SpatialInterest::Create(index, NetworkPeerId::Create(4).Value(), {}, {5, 7}, {previous, members}).HasError());
        ++previous.generation;
        CHECK(SpatialInterest::Create(index, query.recipient, {}, {5, 7}, {previous, members}).HasError());
        ++query.generation;
        InterestProviders relabelled;
        CHECK(Run(relabelled, projection).status == InterestStatus::Failed);
    }

    TEST_CASE_METHOD(SpatialFixture, "Spatial indexing fails closed for ambiguous slots, malformed limits and foreign authorities",
                     "[network][spatial]") {
        const SpatialInterestCut cut{query.session, query.authority, query.generation, query.tick};
        std::array points{SpatialInterestPoint{Object(1), {}}, SpatialInterestPoint{Object(1).NextGeneration().Value(), {}}};
        CHECK(SpatialInterestIndex::Build(cut, {2}, points).HasError());
        points[1] = SpatialInterestPoint{Object(2), {}};
        CHECK(SpatialInterestIndex::Build(cut, {1}, points).HasError());
        auto foreign = cut;
        foreign.authority = ReplicationAuthorityEpoch::Create(42).Value();
        CHECK(SpatialInterestIndex::Build(foreign, {2}, points).HasError());
        const auto index = Build(points);
        CHECK(SpatialInterest::Create(index, query.recipient, {}, {7, 5}).HasError());
        CHECK(SpatialInterest::Create(index, {}, {}, {5, 7}).HasError());
        auto previous = query;
        --previous.tick;
        const std::array unsorted{Object(2), Object(1)};
        const auto invalid = SpatialInterest::Create(index, query.recipient, {}, {5, 7}, {previous, unsorted}).Value();
        InterestProviders providers;
        CHECK(Run(providers, invalid).status == InterestStatus::Failed);
    }

    TEST_CASE_METHOD(SpatialFixture, "Spatial tree matches a reference sphere through shuffled cuts and moving viewers",
                     "[network][spatial]") {
        std::mt19937 generator{104729};
        const auto coordinate = [&] {
            return static_cast<std::int64_t>(generator() % 101) - 50;
        };
        std::vector<SpatialInterestPoint> points;
        std::vector<NetworkObjectId> retained;
        std::array<std::array<std::int64_t, 3>, 256> positions{};
        for (std::size_t i = 0; i < positions.size(); ++i) {
            positions[i] = {coordinate(), coordinate(), coordinate()};
            const auto [x, y, z] = positions[i];
            points.emplace_back(Object(i + 1), Position::FromMillimeters(x, y, z));
            if (i % 3 == 0)
                retained.push_back(Object(i + 1));
        }
        auto prior = query;
        --prior.tick;
        for (int pass = 0; pass < 3; ++pass) {
            std::ranges::shuffle(points, generator);
            const auto index = Build(points);
            for (std::int64_t offset = -50; offset <= 50; offset += 2) {
                const auto viewer = Position::FromMillimeters(offset, 3, -offset);
                const auto projection = SpatialInterest::Create(index, query.recipient, viewer, {13, 27}, {prior, retained}).Value();
                InterestProviders providers;
                REQUIRE(providers.Register(7, query, projection) == InterestStatus::Complete);
                std::array<NetworkObjectId, 256> output{};
                const auto result = providers.Query(query, {4096}, {256}, output);
                REQUIRE(result.status == InterestStatus::Complete);
                std::vector<NetworkObjectId> expected;
                for (std::size_t i = 0; i < positions.size(); ++i) {
                    const auto [x, y, z] = positions[i];
                    const auto radius = (i % 3 == 0) ? 27 : 13;
                    if ((x - offset) * (x - offset) + (y - 3) * (y - 3) + (z + offset) * (z + offset) <= radius * radius)
                        expected.push_back(Object(i + 1));
                }
                CHECK(std::ranges::equal(result.objects, expected));
            }
        }
    }

    TEST_CASE_METHOD(SpatialFixture, "Spatial squared distances never overflow at the maximum radius", "[network][spatial]") {
        constexpr auto radius = std::numeric_limits<std::uint32_t>::max();
        std::array points{SpatialInterestPoint{Object(1), Position::FromMillimeters(radius, 0, 0)},
                          SpatialInterestPoint{Object(2), Position::FromMillimeters(radius, radius, 0)},
                          SpatialInterestPoint{Object(3), Position::FromMillimeters(radius, 1, 0)}};
        const auto projection = SpatialInterest::Create(Build(points), query.recipient, {}, {radius, radius}).Value();
        InterestProviders providers;
        const auto result = Run(providers, projection);
        REQUIRE(result.status == InterestStatus::Complete);
        CHECK(std::ranges::equal(result.objects, std::array{Object(1)}));
    }
}  // namespace Horo::Network
