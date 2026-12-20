#include "Horo/Network/ReplicationInterest.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <stop_token>

namespace Horo::Network {
    namespace {
        struct InterestFixture {
            InterestQuery query{NetworkSessionGeneration::Create(1).Value(), ReplicationAuthorityEpoch::Create(2).Value(),
                                NetworkPeerId::Create(3).Value(), 9, 10};
            std::array<NetworkObjectId, 4> scratch{};
            std::stop_source cancellation;
            InterestProviders providers;

            NetworkObjectId Object(std::uint64_t slot) const {
                return NetworkObjectId::Create(query.authority, slot, 1).Value();
            }

            InterestResult Run(std::uint32_t visits = 4, std::uint32_t candidates = 4) {
                return providers.Query(query, {visits}, {candidates}, scratch, cancellation.get_token());
            }
        };

        class Projection final : public IInterestProjection {
        public:
            std::array<NetworkObjectId, 3> objects{};
            std::stop_source *beforeEmit{};
            std::stop_source *cancel{};
            bool fail{};

            bool Collect(const InterestQuery &query, InterestWriter &writer) const noexcept override {
                for (auto object : objects) {
                    if (!object.IsValid())
                        break;
                    if (!writer.Visit())
                        return false;
                    if (beforeEmit)
                        beforeEmit->request_stop();
                    if (object.Slot() <= query.tick && !writer.Emit(object))
                        return false;
                }
                if (cancel)
                    cancel->request_stop();
                return !fail;
            }
        };
    }  // namespace

    TEST_CASE_METHOD(InterestFixture, "Interest projections union by identity and charge duplicate work", "[network][interest]") {
        Projection first, second;
        first.objects = {Object(3), Object(2)};
        second.objects = {Object(1), Object(3)};
        REQUIRE(providers.Register(7, query, second) == InterestStatus::Complete);
        REQUIRE(providers.Register(2, query, first) == InterestStatus::Complete);
        REQUIRE(providers.Register(7, query, first) == InterestStatus::Invalid);
        auto result = Run();
        REQUIRE(result.status == InterestStatus::Complete);
        REQUIRE(result.objects.size() == 3);
        CHECK(result.objects.front() == Object(1));
        CHECK(result.objects.back() == Object(3));
        REQUIRE(result.costs.size() == 2);
        CHECK(result.costs.front().provider == 2);
        CHECK(result.costs.back().candidates == 2);
        CHECK(result.costs.back().visits == 2);
        CHECK(Run(4, 3).status == InterestStatus::CandidateLimit);
        CHECK(Run(3).status == InterestStatus::WorkLimit);
        CHECK(Run(3).objects.empty());
    }

    TEST_CASE_METHOD(InterestFixture, "Interest rejects competing generations of one slot without losing provider costs",
                     "[network][interest]") {
        const auto original = Object(1);
        const auto replacement = original.NextGeneration().Value();
        Projection first, second;
        REQUIRE(providers.Register(2, query, first) == InterestStatus::Complete);
        SECTION("one provider emits a duplicate and a conflicting generation") {
            first.objects = {replacement, original, replacement};
        }
        SECTION("two providers disagree on the same pinned slot") {
            REQUIRE(providers.Register(7, query, second) == InterestStatus::Complete);
            SECTION("old generation first") {
                first.objects = {original, Object(2)};
                second.objects = {replacement};
            }
            SECTION("new generation first") {
                first.objects = {replacement, Object(2)};
                second.objects = {original};
            }
        }

        const auto result = Run();
        CHECK(result.status == InterestStatus::Invalid);
        CHECK(result.objects.empty());
        CHECK(result.cut == InterestQuery{});
        const bool split = second.objects.front().IsValid();
        REQUIRE(result.costs.size() == (split ? 2u : 1u));
        CHECK(result.costs.front().provider == 2);
        CHECK(result.costs.front().visits == (split ? 2u : 3u));
        CHECK(result.costs.front().candidates == result.costs.front().visits);
        if (split) {
            CHECK(result.costs.back().provider == 7);
            CHECK(result.costs.back().visits == 1);
            CHECK(result.costs.back().candidates == 1);
        }
    }

    TEST_CASE_METHOD(InterestFixture, "Interest aborts the entire cut on provider failure or revocation", "[network][interest]") {
        Projection first, second;
        first.objects = {Object(1)};
        second.objects = {Object(2)};
        std::stop_source lifetime;
        REQUIRE(providers.Register(1, query, first, lifetime.get_token()) == InterestStatus::Complete);
        REQUIRE(providers.Register(2, query, second) == InterestStatus::Complete);
        SECTION("failure") {
            second.fail = true;
            CHECK(Run().status == InterestStatus::Failed);
        }
        SECTION("another provider revokes an earlier provider") {
            second.cancel = &lifetime;
            CHECK(Run().status == InterestStatus::Revoked);
        }
        SECTION("caller cancels during last callback") {
            second.cancel = &cancellation;
            CHECK(Run().status == InterestStatus::Cancelled);
        }
        SECTION("wrong epoch") {
            second.objects[0] = NetworkObjectId::Create(ReplicationAuthorityEpoch::Create(7).Value(), 1, 1).Value();
            CHECK(Run().status == InterestStatus::Invalid);
        }
        SECTION("scene replacement") {
            ++query.generation;
            CHECK(Run().status == InterestStatus::Stale);
        }
        CHECK(Run().objects.empty());
    }

    TEST_CASE_METHOD(InterestFixture, "A stale registration cannot invalidate the pinned provider cut", "[network][interest]") {
        Projection projection;
        projection.objects = {Object(1)};
        REQUIRE(providers.Register(2, query, projection) == InterestStatus::Complete);
        auto foreign = query;
        ++foreign.tick;
        CHECK(providers.Register(1, foreign, projection) == InterestStatus::Stale);
        const auto result = Run();
        REQUIRE(result.status == InterestStatus::Complete);
        REQUIRE(result.costs.size() == 1);
        CHECK(result.costs.front().provider == 2);
        REQUIRE(result.objects.size() == 1);
        CHECK(result.objects.front() == Object(1));
    }

    TEST_CASE_METHOD(InterestFixture, "Stopping between visit and emission charges only the visit", "[network][interest]") {
        Projection projection;
        projection.objects = {Object(1)};
        std::stop_source lifetime;
        REQUIRE(providers.Register(1, query, projection, lifetime.get_token()) == InterestStatus::Complete);
        SECTION("owner cancellation") {
            projection.beforeEmit = &cancellation;
        }
        SECTION("provider revocation") {
            projection.beforeEmit = &lifetime;
        }
        const auto result = Run();
        CHECK(result.status == (cancellation.stop_requested() ? InterestStatus::Cancelled : InterestStatus::Revoked));
        CHECK(result.objects.empty());
        REQUIRE(result.costs.size() == 1);
        CHECK(result.costs.front().visits == 1);
        CHECK(result.costs.front().candidates == 0);
    }

    TEST_CASE_METHOD(InterestFixture, "Revocation ends collection before the next provider is attempted", "[network][interest]") {
        query.tick = 12;
        Projection first, second, third;
        first.objects = {Object(1)};
        second.objects = {Object(2)};
        std::stop_source lifetime;
        std::stop_source unexpectedCall;
        second.cancel = &lifetime;
        third.cancel = &unexpectedCall;
        REQUIRE(providers.Register(1, query, first, lifetime.get_token()) == InterestStatus::Complete);
        REQUIRE(providers.Register(2, query, second) == InterestStatus::Complete);
        REQUIRE(providers.Register(3, query, third) == InterestStatus::Complete);
        const auto result = Run();
        CHECK(result.status == InterestStatus::Revoked);
        CHECK(result.objects.empty());
        CHECK_FALSE(unexpectedCall.stop_requested());
        REQUIRE(result.costs.size() == 2);
        CHECK(result.costs[0].candidates == 1);
        CHECK(result.costs[1].candidates == 1);
    }

    TEST_CASE_METHOD(InterestFixture, "A moving boundary uses the pinned tick and rotates saturated work", "[network][interest]") {
        Projection first, second;
        first.objects = {Object(10)};
        second.objects = {Object(11)};
        for (auto tick : {10u, 11u}) {
            query.tick = tick;
            InterestProviders current;
            REQUIRE(current.Register(1, query, first) == InterestStatus::Complete);
            REQUIRE(current.Register(2, query, second) == InterestStatus::Complete);
            auto saturated = current.Query(query, {1}, {4}, scratch);
            REQUIRE(saturated.status == InterestStatus::WorkLimit);
            REQUIRE(saturated.objects.empty());
            REQUIRE(saturated.costs.size() == 2);
            CHECK(saturated.costs[0].provider == 1 + tick % 2);
            CHECK(saturated.costs[0].visits == 1);
            CHECK(saturated.costs[1].visits == 0);
            auto complete = current.Query(query, {2}, {4}, scratch);
            REQUIRE(complete.status == InterestStatus::Complete);
            CHECK(complete.objects.size() == tick - 9);
            CHECK(current.Register(3, query, first) == InterestStatus::Invalid);
        }
    }

    TEST_CASE_METHOD(InterestFixture, "Provider registration, scratch and visit admission are bounded", "[network][interest]") {
        Projection projection;
        REQUIRE(providers.Register(0, query, projection) == InterestStatus::Invalid);
        for (std::uint32_t id = 1; id <= InterestProviders::Capacity; ++id)
            REQUIRE(providers.Register(id, query, projection) == InterestStatus::Complete);
        CHECK(providers.Register(99, query, projection) == InterestStatus::ProviderLimit);
        CHECK(Run(0).status == InterestStatus::Invalid);
        CHECK(Run(4, 5).status == InterestStatus::Invalid);
        CHECK(Run().status == InterestStatus::Complete);
    }
}  // namespace Horo::Network
