#pragma once

/** @file DecisionGraphLayoutTypes.h @brief Authored canvas placement and revision-fenced layout commands. */

#include "../DecisionGraphDocumentFence.h"
#include "Horo/AI/DecisionIdentity.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Horo::Editor {
    /** @brief Authored placement in unscaled canvas units, addressed by stable source identity. */
    struct DecisionNodePlacement final {
        AI::DecisionNodeId node;
        float x{};
        float y{};
        auto operator<=>(const DecisionNodePlacement &) const = default;
    };

    /** @brief Bounded ordered set of position overrides separate from Decision topology. */
    using DecisionGraphLayout = std::vector<DecisionNodePlacement>;

    inline constexpr std::size_t MaximumDecisionLayoutNodes = 1024;
    inline constexpr float MaximumDecisionLayoutCoordinate = 1'000'000.0F;

    enum class DecisionLayoutOperation : std::uint8_t {
        Move,
        AutoLayout
    };

    /** @brief One revision-fenced drag or explicit auto-layout command. */
    struct DecisionGraphLayoutRequest final {
        DecisionGraphDocumentFence fence;
        DecisionLayoutOperation operation{DecisionLayoutOperation::Move};
        DecisionGraphLayout placements;
    };
}  // namespace Horo::Editor
