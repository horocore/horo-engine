#pragma once

/** @file DecisionGraphLayout.h @brief In-memory placement operations for Decision graph projections. */

#include "DecisionGraphLayoutTypes.h"
#include "Horo/Foundation/Result.h"

namespace Horo::Editor {
    struct GraphViewSnapshot;

    /** @brief Computes deterministic logical positions across reachable graph layers. */
    [[nodiscard]] DecisionGraphLayout AutomaticDecisionLayout(const GraphViewSnapshot &graph);
    /** @brief Applies only bounded positions for nodes in the current revision. */
    [[nodiscard]] Result<DecisionGraphLayout> ApplyDecisionLayout(const GraphViewSnapshot &graph, const DecisionGraphLayout &current,
                                                                  const DecisionGraphLayoutRequest &request);
    /** @brief Retains placements for surviving stable authored nodes after a semantic edit. */
    [[nodiscard]] DecisionGraphLayout PruneDecisionLayout(const DecisionGraphLayout &layout, const GraphViewSnapshot &graph);
}  // namespace Horo::Editor
