#pragma once

/** @file EnvironmentQueryWorkspaceState.h @brief Owner-thread EQS authoring, history and preview state. */

#include "EnvironmentQueryWorkspaceSource.h"
#include "Horo/AI/LatticeQueryAuthoringFactory.h"
#include "Horo/AI/QueryContextProviderAccess.h"
#include "Horo/Editor/SemanticDocumentHistory.h"
#include "Horo/Foundation/JobHandle.h"
#include "Horo/Foundation/Sha256.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "preview/EnvironmentQueryPreviewNavigation.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>

namespace Horo::Editor {
    /** @brief Immutable semantic root retained by both history and the active Query draft. */
    struct EnvironmentQueryState final {
        std::shared_ptr<const AI::EnvironmentQueryAsset> source;
        EditableEnvironmentQuerySettings settings;
        Sha256Digest digest;
        std::size_t bytes{};
    };

    /** @brief One semantic history entry for an authored Query. */
    struct EnvironmentQueryHistoryEntry final {
        EnvironmentQueryState before;
        EnvironmentQueryState after;
        std::size_t bytes{};
    };

    /** @brief Current and last accepted Query source evidence for one exact document opening. */
    struct EditorWorkspaceController::EnvironmentQueryDraft final {
        EnvironmentQueryState current;
        std::shared_ptr<const AI::EnvironmentQueryAsset> savedSource;
        Sha256Digest saved;
        Sha256Digest sidecar;
        std::size_t acceptedBytes{};
        SemanticDocumentHistory<EnvironmentQueryHistoryEntry> history{};
        std::uint64_t recoveryRevision{};
        bool recoveryAttempted{};
        std::shared_ptr<const DocumentRecoveryRecord> acceptedRecovery;
    };

    /** @brief Detached result slot written by one worker before the JobHandle publishes its terminal state. */
    struct EnvironmentQueryPreviewWork final {
        DocumentInstanceId instance;
        JobHandle job;
        std::shared_ptr<std::shared_ptr<const AI::QueryDebugSnapshot>> result;
    };

    /** @brief Owns workspace EQS drafts and preview state on the controller's owner thread. */
    struct EditorWorkspaceController::EnvironmentQueryWorkspaceState final {
        /** @brief Retains the configured EQS capabilities once. @param dependencies Host borrows that outlive the workspace. */
        explicit EnvironmentQueryWorkspaceState(const EditorWorkspaceDependencies &dependencies)
            : latticeFactory(dependencies.latticeQueryFactory), contextAccess(dependencies.queryContextAccess),
              previewPhysics(dependencies.queryPreviewPhysics), previewNavigation(dependencies.queryPreviewNavigation) {}

        /** @brief Captures detached path evaluation for one exact authoring Scene and query stage.
         * @param workspace Controller owning the matching document and registry pin.
         * @param scene Current committed editor preview Scene.
         * @param anchor Selected authored querier.
         * @param stage Exact Navigation test to evaluate.
         * @return Owned evaluator or the typed capture failure.
         */
        [[nodiscard]] Result<EnvironmentQueryPreviewNavigation::Evaluate> CaptureNavigation(
            EditorWorkspaceController &workspace, const Runtime::RuntimeSceneView &scene, SceneObjectId anchor, AI::QueryStageId stage) const;

        const AI::LatticeQueryAuthoringFactory latticeFactory;
        const AI::QueryContextProviderAccess contextAccess;
        const EnvironmentQueryPreviewPhysics *const previewPhysics;
        const EnvironmentQueryPreviewNavigation *const previewNavigation;
        std::optional<EnvironmentQueryPreviewWork> previewWork;
        EnvironmentQueryDocumentFence playDigestFence;
        Runtime::SceneRuntimeId playDigestRuntime;
        std::optional<Sha256Digest> playDigest;
        std::map<DocumentInstanceId, EnvironmentQueryDraft> drafts;
    };
}  // namespace Horo::Editor
