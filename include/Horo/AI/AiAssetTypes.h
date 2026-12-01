#pragma once

/** @file AiAssetTypes.h @brief Canonical registered AI asset types and authored source suffixes. */

#include <cstdint>
#include <string_view>

namespace Horo::AI {
    /** @brief Runtime plan family expected by one decision asset or dependency. */
    enum class DecisionPlanKind : std::uint8_t {
        BehaviorTree,
        StateMachine,
        Utility,
        Count,
    };

    /** @brief Returns the canonical registered project asset type for a decision family.
     * @param kind Exact semantic family. @return Stable type name or empty for an invalid family.
     */
    [[nodiscard]] constexpr std::string_view DecisionAssetType(const DecisionPlanKind kind) noexcept {
        using enum DecisionPlanKind;
        switch (kind) {
            case BehaviorTree:
                return "core.behavior_tree";
            case StateMachine:
                return "core.state_machine";
            case Utility:
                return "core.utility";
            default:
                return {};
        }
    }

    /** @brief Canonical semantic asset type shared by decision cooking and authoritative runtime admission. */
    inline constexpr std::string_view BlackboardSchemaAssetType = "core.blackboard_schema";
    inline constexpr std::string_view BlackboardSchemaSourceExtension = ".horo_bb"; /**< Native authored Blackboard schema suffix. */

    /** @brief Asset Registry type identity for an authored EQS source with a .horo_eqs file extension. */
    inline constexpr std::string_view EnvironmentQuerySourceAssetType = "core.environment_query";
    inline constexpr std::string_view EnvironmentQuerySourceExtension = ".horo_eqs"; /**< Native authored query source suffix. */
}  // namespace Horo::AI
