#pragma once

/** @file WorkspaceHistoryShortcut.h @brief Shared Save and history priority for editor document surfaces. */

#include "EditorInputActions.h"

#include <optional>

namespace Horo::Editor {
    /** @brief Document action selected by the application's shortcut priority. */
    enum class WorkspaceHistoryShortcut { Save, Redo, Undo };

    /**
     * @brief Consumes the first eligible application shortcut for the active view.
     * @param router Canonical input router.
     * @param context Borrowed live workspace input context.
     * @param allowHistory Whether the current surface leaves undo and redo to the workspace.
     * @return Save, Redo, Undo, or no application shortcut for this frame.
     */
    [[nodiscard]] inline std::optional<WorkspaceHistoryShortcut> ReadWorkspaceHistoryShortcut(
        Input::InputRouter &router, const Input::InputContextToken &context, const bool allowHistory) {
        using enum WorkspaceHistoryShortcut;
        if (router.ReadAction(context, Input::ActionId{kActionSave}).pressed)
            return Save;
        if (!allowHistory)
            return {};
        if (router.ReadAction(context, Input::ActionId{kActionRedo}).pressed)
            return Redo;
        if (router.ReadAction(context, Input::ActionId{kActionUndo}).pressed)
            return Undo;
        return {};
    }
}  // namespace Horo::Editor
