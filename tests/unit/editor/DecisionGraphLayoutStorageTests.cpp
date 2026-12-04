#include "editor/screens/workspace/ai/decisions/graph/DecisionGraphLayoutStorage.h"

#include <catch2/catch_test_macros.hpp>

namespace Horo::Editor {
    TEST_CASE("Decision sidecar sorts placements and rejects an unrelated graph identity", "[unit][editor][decision-graph][layout]") {
        const auto asset = Assets::AssetId::FromBytes({1});
        const auto graph = AI::DecisionGraphAssetId::Create(7).Value();
        const auto otherGraph = AI::DecisionGraphAssetId::Create(8).Value();
        const auto first = AI::DecisionNodeId::Create(1).Value();
        const auto second = AI::DecisionNodeId::Create(2).Value();
        const DecisionGraphLayout ordered{{first, 1, 2}, {second, 3, 4}};
        const auto encoded = EncodeDecisionLayout({ordered[1], ordered[0]}, asset, graph);
        REQUIRE(encoded.HasValue());
        const auto decoded = DecodeDecisionLayout(encoded.Value(), asset, graph);
        REQUIRE(decoded.HasValue());
        CHECK(decoded.Value() == ordered);
        CHECK(DecodeDecisionLayout(encoded.Value(), asset, otherGraph).HasError());
    }

    TEST_CASE("Decision layout merge retains independent replacements and removals", "[editor][decision-graph][layout]") {
        const auto first = AI::DecisionNodeId::Create(1).Value();
        const auto second = AI::DecisionNodeId::Create(2).Value();
        const auto third = AI::DecisionNodeId::Create(3).Value();
        const DecisionGraphLayout base{{first, 1, 1}, {second, 2, 2}};
        const DecisionGraphLayout local{{first, 3, 3}, {second, 2, 2}};
        const DecisionGraphLayout disk{{first, 1, 1}, {third, 4, 4}};
        const DecisionGraphLayout expected{{first, 3, 3}, {third, 4, 4}};
        const auto merged = MergeDecisionLayouts(base, local, disk);
        REQUIRE(merged.HasValue());
        CHECK(merged.Value() == expected);
    }
}  // namespace Horo::Editor
