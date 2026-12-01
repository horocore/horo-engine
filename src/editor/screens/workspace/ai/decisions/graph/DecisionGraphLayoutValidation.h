#pragma once

/** @file DecisionGraphLayoutValidation.h @brief Internal placement admission shared by model and sidecar codecs. */

#include "DecisionGraphLayoutTypes.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace Horo::Editor::DecisionLayoutDetail {
    /** @brief Rejects non-finite, repeated or out-of-budget placements before publication. */
    inline bool ValidPlacements(const DecisionGraphLayout &layout) {
        if (layout.size() > MaximumDecisionLayoutNodes)
            return false;
        std::set<AI::DecisionNodeId> seen;
        return std::ranges::all_of(layout, [&](const auto &position) {
            return position.node.IsValid() && std::isfinite(position.x) && std::isfinite(position.y) &&
                   std::abs(position.x) <= MaximumDecisionLayoutCoordinate && std::abs(position.y) <= MaximumDecisionLayoutCoordinate &&
                   seen.insert(position.node).second;
        });
    }
}  // namespace Horo::Editor::DecisionLayoutDetail
