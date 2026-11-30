#pragma once

/** @file EnvironmentQueryGameplay.h @brief Bounded gameplay-owned point tests for cooked EQS. */

#include "Horo/AI/EnvironmentQueryExecution.h"
#include "Horo/AI/EnvironmentQueryGameplayRegistry.h"

namespace Horo::AI {
    /** @brief Appends or updates a native test, or removes an existing test when properties are absent. */
    [[nodiscard]] Result<EnvironmentQueryAsset> EditGameplayPointTest(const EnvironmentQueryAsset &source,
                                                                      const QuerySchemaRegistry &registry, QueryTestId test,
                                                                      QueryStageId stage,
                                                                      std::optional<std::span<const QueryPropertyValue>> properties);

    /** @brief Composes one registered gameplay stage with a bounded built-in point generator. */
    [[nodiscard]] Result<PreparedPointQueryTest> PrepareGameplayPointTest(
        const EnvironmentQueryPlan &plan, QueryStageId stage, const QuerySchemaRegistry &schema, const Runtime::RuntimeSceneView &scene,
        const QueryExecutionInputs &inputs, const QueryExecutionSettings &settings,
        const std::shared_ptr<const GameplayQueryTestRegistry> &gameplay, const LivePointQueryGenerator *live);
}  // namespace Horo::AI
