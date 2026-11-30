#pragma once
/** @file DecisionGraphSourceReader.h
 * @brief Canonical decoding of captured registered Decision graph sources.
 */
#include "Horo/AI/DecisionGraphCompiler.h"

namespace Horo::Assets {
    struct AssetCookPinnedSource;
}  // namespace Horo::Assets

namespace Horo::Application {
    inline constexpr std::string_view DecisionBehaviorTreeSourceType = AI::DecisionAssetType(AI::DecisionPlanKind::BehaviorTree);
    inline constexpr std::string_view DecisionStateMachineSourceType = AI::DecisionAssetType(AI::DecisionPlanKind::StateMachine);
    inline constexpr std::string_view DecisionUtilitySourceType = AI::DecisionAssetType(AI::DecisionPlanKind::Utility);

    /** @brief Decodes one captured registered graph using the cooker's canonical family and project-path checks. */
    [[nodiscard]] Result<AI::DecisionGraphSource> DecodeRegisteredDecisionGraphSource(const Assets::AssetCookPinnedSource &file,
                                                                                      AI::DecisionCompilationLimits limits = {});
}  // namespace Horo::Application
