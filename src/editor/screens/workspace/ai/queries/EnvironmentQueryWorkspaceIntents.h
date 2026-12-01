#pragma once

/** @file EnvironmentQueryWorkspaceIntents.h @brief Revision-fenced preview and editing requests for authored queries. */

#include "EnvironmentQueryDocumentFence.h"
#include "Horo/AI/EnvironmentQueryAuthoringValues.h"
#include "Horo/AI/EnvironmentQueryValues.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Scene/SceneObjectId.h"
#include "editor/core/document/EditorDocumentRevision.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

namespace Horo::AI {
    struct QueryDebugSnapshot;
}

namespace Horo::Editor {
    struct DocumentRecoveryRecord;

    /** @brief One workspace-only preview action. */
    enum class EnvironmentQueryPreviewAction : std::uint8_t {
        Run,
        Cancel,
        FocusCandidate
    };

    /** @brief A request correlated to the exact saved query and current authored Scene. */
    struct EnvironmentQueryPreviewRequest final {
        DocumentInstanceId instance;
        Sha256Digest source;
        DocumentRevision scene;
        std::optional<SceneSource::SceneObjectId> anchor;
        EnvironmentQueryPreviewAction action{EnvironmentQueryPreviewAction::Run};
        std::optional<SceneSource::SceneObjectId> target;
        std::shared_ptr<const AI::QueryDebugSnapshot> previewEvidence; /**< Exact presented publication for candidate navigation. */
        std::optional<std::uint32_t> candidate;
    };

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

    /** @brief An optional structural edit that appends a typed test or removes one exact stage. */
    using EnvironmentQueryStageChange =
        std::variant<std::monostate, AI::QueryPointDistanceTest, EnvironmentQueryVisibilityStageAddition,
                     EnvironmentQueryNavigationStageAddition, AI::QueryStageId, EnvironmentQueryGameplayStageEdit>;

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
