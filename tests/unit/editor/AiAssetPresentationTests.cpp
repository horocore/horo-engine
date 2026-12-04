#include "Horo/AI/AiAssetTypes.h"
#include "Horo/Editor/EditorIcons.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "editor/screens/workspace/ai/AiAssetPresentation.h"

#include <array>
#include <catch2/catch_test_macros.hpp>

namespace Horo::Editor {
    TEST_CASE("AI asset families resolve stable document routes and distinct icons", "[unit][editor][ai][assets][headless]") {
        using AI::DecisionAssetType;
        using AI::DecisionPlanKind;
        const std::array expected{
            AiAssetPresentation{AI::BlackboardSchemaAssetType, DocumentKind::BlackboardSchema, Ui::UiIcon::AiBlackboard},
            AiAssetPresentation{DecisionAssetType(DecisionPlanKind::BehaviorTree), DocumentKind::DecisionGraph, Ui::UiIcon::AiBehaviorTree},
            AiAssetPresentation{DecisionAssetType(DecisionPlanKind::StateMachine), DocumentKind::DecisionGraph, Ui::UiIcon::AiStateMachine},
            AiAssetPresentation{DecisionAssetType(DecisionPlanKind::Utility), DocumentKind::DecisionGraph, Ui::UiIcon::AiUtility},
            AiAssetPresentation{AI::EnvironmentQuerySourceAssetType, DocumentKind::EnvironmentQuery, Ui::UiIcon::AiEnvironmentQuery},
        };
        for (const auto &family : expected) {
            CAPTURE(family.type);
            const auto *actual = FindAiAssetPresentation(family.type);
            REQUIRE(actual != nullptr);
            CHECK(actual->type == family.type);
            CHECK(actual->route == family.route);
            CHECK(actual->icon == family.icon);
        }
        CHECK(FindAiAssetPresentation("game.custom_source") == nullptr);
        CHECK(DecisionAssetType(DecisionPlanKind::Count).empty());
    }
}  // namespace Horo::Editor
