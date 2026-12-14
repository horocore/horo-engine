#pragma once

/** @file WorkspaceHistoryShortcut.h @brief Shared Save and history priority for editor document surfaces. */

namespace Horo::Editor {
    /** @brief Document action selected by the application's shortcut priority. */
    enum class WorkspaceHistoryShortcut {
        Save,
        Redo,
        Undo
    };
}  // namespace Horo::Editor
