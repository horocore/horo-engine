#include "AiAssetPresentation.h"

#include "Horo/AI/AiAssetTypes.h"
#include "Horo/Editor/EditorIcons.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"

#include <algorithm>
#include <array>

namespace Horo::Editor {
    /** @copydoc FindAiAssetPresentation */
    const AiAssetPresentation *FindAiAssetPresentation(std::string_view type) noexcept {
        static constexpr std::array families{
            AiAssetPresentation{AI::BlackboardSchemaAssetType, DocumentKind::BlackboardSchema, Ui::UiIcon::AiBlackboard},
            AiAssetPresentation{AI::DecisionAssetType(AI::DecisionPlanKind::BehaviorTree), DocumentKind::DecisionGraph,
                                Ui::UiIcon::AiBehaviorTree},
            AiAssetPresentation{AI::DecisionAssetType(AI::DecisionPlanKind::StateMachine), DocumentKind::DecisionGraph,
                                Ui::UiIcon::AiStateMachine},
            AiAssetPresentation{AI::DecisionAssetType(AI::DecisionPlanKind::Utility), DocumentKind::DecisionGraph, Ui::UiIcon::AiUtility},
            AiAssetPresentation{AI::EnvironmentQuerySourceAssetType, DocumentKind::EnvironmentQuery, Ui::UiIcon::AiEnvironmentQuery},
        };
        const auto found = std::ranges::find(families, type, &AiAssetPresentation::type);
        return found == families.end() ? nullptr : &*found;
    }
}  // namespace Horo::Editor
