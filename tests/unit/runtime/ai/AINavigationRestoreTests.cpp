#include "AiSceneTestSupport.h"
#include "Horo/AI/AINavigationMovementTask.h"
#include "navigation/NavigationCoordinatorTestFixtures.h"

namespace Horo::AI {
    namespace {
        using namespace Navigation;
        using TestSupport::RestoreHarness;

        NavigationMovementObservation Observation() {
            const auto activation = Navigation::TestSupport::Activation(7);
            return {.binding = {Navigation::TestSupport::World(), activation.scene, activation.sceneGeneration},
                    .path = {.provenance = CoordinatorTestSupport::Source()}};
        }

        AiNavigationRestoreBinding Binding() {
            return {TestSupport::MakeIdentity<BlackboardKeyId>(71), Math::WorldCoordinate64::FromMillimeters(9000000000000, 0, 0), 1};
        }

        NavigationMovementRequest Policy() {
            return {.query = Navigation::TestSupport::Request().requirement, .capabilityRevision = 1};
        }
    }  // namespace

    TEST_CASE("Restored AI goals reproject durable points against the new Navigation origin", "[ai][navigation][save]") {
        RestoreHarness harness{BlackboardValueKind::WorldCoordinate, BlackboardScalarValue{Math::WorldCoordinate64{}}};
        auto population = harness.Capture();
        const auto point = Math::WorldCoordinate64::FromMillimeters(9000000010000, -500, 3000);
        RestoreHarness::Blackboard(population).entries.front().value = BlackboardScalarValue{point};
        const auto encoded = EncodeAiCanonicalStateRecord(population, 4096);
        REQUIRE(encoded.HasValue());
        const auto decoded = DecodeAiCanonicalStateRecord(encoded.Value(), 4096);
        REQUIRE(decoded.HasValue());
        REQUIRE(harness.runtime.CommitRestoreAtSafePoint(harness.Stage(decoded.Value())).HasValue());
        const auto ai = harness.runtime.CapabilityAtSafePoint();
        const auto agent = ai.ResolveAgent(population.agents.front().authored.agent);
        REQUIRE(agent.HasValue());
        auto policy = Policy();
        policy.entity = NavigationAgentOwner{Observation().binding.scene, 1, 1};
        const auto request = RestoreNavigationIntent(ai, agent.Value(), Binding(), policy, Observation());
        REQUIRE(request.HasValue());
        CHECK_FALSE(request.Value().entity);
        CHECK(request.Value().destination == Math::Vec3{10, -0.5F, 3});
        auto stale = Observation();
        ++stale.path.provenance.originRevision;
        TestSupport::ExpectError(RestoreNavigationIntent(ai, agent.Value(), Binding(), policy, stale), NavigationErrors::StaleSnapshot);
    }

    TEST_CASE("AI follow restarts only for the reconstituted target generation", "[ai][navigation][save]") {
        RestoreHarness harness{true};
        auto current = Observation();
        current.target = NavigationMovementTarget{{current.binding.scene, 1, 1}, {}, 1};
        auto policy = Policy();
        policy.mode = NavigationMovementMode::Follow;
        auto ai = harness.runtime.CapabilityAtSafePoint();
        const auto restart = [&] {
            return RestoreNavigationIntent(ai, harness.handle, Binding(), policy, current);
        };
        const auto live = restart();
        REQUIRE(live.HasValue());
        CHECK(live.Value().entity == current.target->owner);
        ++current.target->owner.entityGeneration;
        TestSupport::ExpectError(restart(), AIErrors::CanonicalRestoreStale);
        current.target.reset();
        TestSupport::ExpectError(restart(), AIErrors::CanonicalRestoreStale);
        current.path.provenance.snapshot = {};
        TestSupport::ExpectError(restart(), NavigationErrors::StaleSnapshot);
    }

    TEST_CASE("A non-navigation blackboard value cannot synthesize a default destination", "[ai][navigation][save]") {
        RestoreHarness harness;
        const auto request =
            RestoreNavigationIntent(harness.runtime.CapabilityAtSafePoint(), harness.handle, Binding(), Policy(), Observation());
        TestSupport::ExpectError(request, AIErrors::BlackboardValueInvalid);
    }
}  // namespace Horo::AI
