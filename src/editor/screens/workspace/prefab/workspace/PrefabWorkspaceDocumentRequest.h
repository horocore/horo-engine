#pragma once

/** @file PrefabWorkspaceDocumentRequest.h @brief Fenced Prefab document intent carried through the workspace. */

#include "editor/screens/workspace/prefab/document/PrefabDocumentCommands.h"

#include <filesystem>
#include <memory>
#include <optional>

namespace Horo::Editor {
    struct DocumentRecoveryRecord;
    struct EditorWorkspaceViewCommandData;
    struct PrefabExternalComparison;

    /** @brief One source operation with the evidence captured when it was selected. */
    struct PrefabWorkspaceDocumentRequest final {
        PrefabDocumentFence fence;
        PrefabDocumentAction action{PrefabDocumentAction::Save};
        std::optional<PrefabSourceEdit> edit;
        std::shared_ptr<const DocumentRecoveryRecord> recovery;
        std::shared_ptr<const PrefabExternalComparison> externalComparison;
        std::optional<std::filesystem::path> saveDestination;
    };

    /** @brief Stages a Prefab request in the current frame while retaining other frame data.
     * @param command Workspace command being assembled.
     * @param request Detached operation and its exact source evidence.
     */
    void StagePrefabDocumentCommand(EditorWorkspaceViewCommandData &command, PrefabWorkspaceDocumentRequest request);

    /** @brief Creates a workspace command for a standalone Prefab request.
     * @param request Detached operation and its exact source evidence.
     * @return Workspace command carrying the given request.
     */
    [[nodiscard]] EditorWorkspaceViewCommandData MakePrefabDocumentCommand(PrefabWorkspaceDocumentRequest request);
}  // namespace Horo::Editor
