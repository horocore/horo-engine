#pragma once

/** @file WorkspaceInputShortcut.h @brief Arbitration of workspace actions against focus and capture. */

#include "WorkspaceHistoryShortcut.h"
#include "WorkspaceSceneShortcut.h"

#include <optional>
#include <variant>

namespace Horo::Editor {
    /** @brief Interaction evidence supplied by the workspace for one input frame. */
    struct WorkspaceShortcutContext final {
        std::optional<WorkspaceSceneShortcutTarget> sceneTarget; /**< Empty for a document that only owns history actions. */
        bool textInputOwned{};
        bool popupOpen{};
    };

    using WorkspaceInputShortcut = std::variant<std::monostate, WorkspaceHistoryShortcut, EditorTransformTool, WorkspaceSelectionShortcut>;

    /** @brief Reads one workspace action, with Save admitted before text or popup suppression.
     * @param router Canonical action router.
     * @param context Borrowed live workspace input context.
     * @param focus Current scene admission and GUI capture evidence.
     * @return First eligible action. Suppressed actions remain unconsumed.
     */
    [[nodiscard]] WorkspaceInputShortcut ReadWorkspaceInputShortcut(Input::InputRouter &router, const Input::InputContextToken &context,
                                                                    const WorkspaceShortcutContext &focus);
}  // namespace Horo::Editor
