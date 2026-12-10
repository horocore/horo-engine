#pragma once

/** @file EnvironmentQueryWorkspaceIntents.h @brief Revision-fenced preview and editing requests for authored queries. */

#include "EnvironmentQueryDocumentFence.h"
#include "EnvironmentQueryPreviewRequest.h"
#include "Horo/AI/EnvironmentQueryAuthoringValues.h"
#include "Horo/AI/EnvironmentQueryValues.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

namespace Horo::Editor {
    struct DocumentRecoveryRecord;

    /** @brief Ordinary semantic edit and history actions from the saved Query tab. */
    enum class EnvironmentQueryEditAction : std::uint8_t {
        Apply,
        Undo,
        Redo,
        Save,
        ReloadExternal,
        MergeExternal,
        KeepLocal,
        RestoreRecovery,
        DiscardRecovery
    };

    /** @brief Adds a visibility stage using the exact current project query channel. */
    struct EnvironmentQueryVisibilityStageAddition final {
        std::array<std::uint8_t, 16> channel;
    };

    /** @brief Adds a navigation stage with an optional path cost score. */
    struct EnvironmentQueryNavigationStageAddition final {
        std::optional<double> maximumScoredCost;
        std::uint32_t scoreWeight{1};
    };

    /** @brief Native point-test edit, keyed by exact descriptor and optional existing stage identity. */
    struct EnvironmentQueryGameplayStageEdit final {
        AI::QueryTestId test;
        AI::QueryStageId stage;                                        /**< Empty when appending a test. */
        std::optional<std::vector<AI::QueryPropertyValue>> properties; /**< Empty optional removes a stage. */
    };

    /** @brief Swaps the authored order of two adjacent tests in the displayed revision. */
    struct EnvironmentQueryStageMove final {
        AI::QueryStageId stage;
        AI::QueryStageId adjacent;
    };

    /** @brief An optional structural edit of one exact typed test or its order. */
    using EnvironmentQueryStageChange = std::variant<std::monostate, AI::QueryPointDistanceTest, EnvironmentQueryVisibilityStageAddition,
                                                     EnvironmentQueryNavigationStageAddition, AI::QueryStageId,
                                                     EnvironmentQueryGameplayStageEdit, EnvironmentQueryStageMove>;

    /** @brief A typed transaction correlated to exactly one authoring revision. */
    struct EnvironmentQueryEditRequest final {
        EnvironmentQueryDocumentFence fence;
        EnvironmentQueryEditAction action{EnvironmentQueryEditAction::Apply};
        std::optional<AI::BuiltinPointQuerySettings> settings;
        EnvironmentQueryStageChange stageChange;
        std::shared_ptr<const DocumentRecoveryRecord> recovery;
        std::optional<AI::BuiltinPerceptionQuerySettings> perception;
    };
}  // namespace Horo::Editor
