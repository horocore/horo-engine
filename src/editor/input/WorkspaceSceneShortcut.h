#pragma once

/** @file WorkspaceSceneShortcut.h
 * @brief Input shortcuts shared by the workspace's scene and graph surfaces.
 */

#include "editor/project_model/EditorTransformTool.h"

#include <variant>

namespace Horo::Input {
    class InputRouter;
    class InputContextToken;
}  // namespace Horo::Input

namespace Horo::Editor {
    /** @brief The surface that receives scene-level shortcuts after application actions. */
    enum class WorkspaceSceneShortcutTarget {
        Viewport,
        ObjectSelection,
        PCGGraph
    };

    /** @brief An action whose exact object or graph selection is supplied by the workspace. */
    enum class WorkspaceSelectionShortcut {
        DuplicateObject,
        DeleteObject,
        DeleteGraphSelection
    };

    using WorkspaceSceneShortcut = std::variant<std::monostate, EditorTransformTool, WorkspaceSelectionShortcut>;

    /** @brief Reads the first eligible scene or graph shortcut for this frame.
     * @param router Canonical action router.
     * @param context Borrowed live workspace input context.
     * @param target Focus and selection evidence supplied by the workspace owner.
     * @return The selected tool, a selection action, or an empty result.
     */
    [[nodiscard]] WorkspaceSceneShortcut ReadWorkspaceSceneShortcut(Input::InputRouter &router, const Input::InputContextToken &context,
                                                                    WorkspaceSceneShortcutTarget target);
}  // namespace Horo::Editor
