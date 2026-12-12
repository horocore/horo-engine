#pragma once

/** @file EditorWorkspaceSceneDocumentState.h @brief Owning state for the workspace's authored Scene and history. */

#include "Horo/Editor/SceneDocumentTransaction.h"
#include "Horo/Foundation/CancellationToken.h"
#include "editor/core/document/SceneDocument.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"

#include <cstdint>
#include <functional>
#include <optional>

namespace Horo::Editor {
    /** @brief Stable storage for the authored document and the commands that borrow it. */
    struct EditorWorkspaceController::SceneDocumentState final {
        /** @brief One pending review of the exact Scene opening, with its single-use preview and authorization. */
        struct AgentSceneReview final {
            std::uint64_t id;
            CancellationSource lifetime;
            SceneTransactionContext context;
            SceneDocumentTransactions owner;
            SceneDocumentTransactions::ReplacementPreview preview;
            std::function<bool()> authorized;
            DocumentChangeKind kind;
            bool impactConfirmed{};
        };

        SceneDocument document;
        EditorHistory history;
        SceneDocumentTransactions prefabTransactions;
        std::optional<SceneDocumentTransactions> physicsTransactions;
        std::optional<SceneDocumentTransactions> collisionTransactions;
        SceneDocumentCommandExecutor commands{document, history};
        SceneDocumentTransactions inspectorTransactions;
        CreateSceneObjectUseCase createObject{document, commands};
        InstantiateSceneAssetUseCase instantiateAsset{document, commands};
        std::optional<SceneDocumentSnapshot> deferredRuntimeSnapshot;
        std::optional<AgentSceneReview> agentReview;
        /** @brief Tracks an approval while this workspace owns the matching recovery fingerprint. */
        enum class ApprovalCheckpoint {
            None,
            Recorded,
            Undone
        };
        ApprovalCheckpoint approvalCheckpoint{};
    };

    /** @copydoc EditorWorkspaceController::SceneState */
    inline EditorWorkspaceController::SceneDocumentState &EditorWorkspaceController::SceneState() noexcept {
        return *m_sceneDocumentState;
    }

    /** @copydoc EditorWorkspaceController::SceneState */
    inline const EditorWorkspaceController::SceneDocumentState &EditorWorkspaceController::SceneState() const noexcept {
        return *m_sceneDocumentState;
    }
}  // namespace Horo::Editor
