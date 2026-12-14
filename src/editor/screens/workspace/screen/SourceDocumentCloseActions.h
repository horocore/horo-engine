#pragma once

/** @file SourceDocumentCloseActions.h @brief Workspace adapters for revision-fenced close confirmation. */

#include "editor/modals/source_document/SourceDocumentCloseModal.h"

namespace Horo::Editor {
    class EditorWorkspaceController;
    struct SourceSaveRequest;
    struct BlackboardDocumentFence;
    struct DecisionGraphDocumentFence;
    struct EnvironmentQueryDocumentFence;
    struct UiCanvasDocumentStateId;

    /**
     * @brief Adapts the workspace's source close command to the confirmation modal.
     * @param controller Borrowed workspace owner, guarded by the modal's weak lifetime.
     * @param request Frozen source revision.
     * @return Operation applying the close decision to that revision.
     */
    [[nodiscard]] SourceDocumentCloseModal::Close BindSourceDocumentClose(EditorWorkspaceController &controller, SourceSaveRequest request);
    /** @brief Binds a canvas state to the workspace's revision-fenced close operation. */
    [[nodiscard]] SourceDocumentCloseModal::Close BindSourceDocumentClose(EditorWorkspaceController &controller,
                                                                          UiCanvasDocumentStateId state);
    /** @brief Binds a Blackboard revision to the workspace's revision-fenced close operation. */
    [[nodiscard]] SourceDocumentCloseModal::Close BindSourceDocumentClose(EditorWorkspaceController &controller,
                                                                          BlackboardDocumentFence fence);
    /** @brief Binds a Decision graph revision to the workspace's revision-fenced close operation. */
    [[nodiscard]] SourceDocumentCloseModal::Close BindSourceDocumentClose(EditorWorkspaceController &controller,
                                                                          DecisionGraphDocumentFence fence);
    /** @brief Binds an Environment Query revision to the workspace's revision-fenced close operation. */
    [[nodiscard]] SourceDocumentCloseModal::Close BindSourceDocumentClose(EditorWorkspaceController &controller,
                                                                          EnvironmentQueryDocumentFence fence);
}  // namespace Horo::Editor
