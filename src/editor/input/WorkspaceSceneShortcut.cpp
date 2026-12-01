#include "WorkspaceSceneShortcut.h"

#include "EditorInputActions.h"

#include <array>
#include <utility>

namespace Horo::Editor {
    /** @copydoc ReadWorkspaceSceneShortcut */
    WorkspaceSceneShortcut ReadWorkspaceSceneShortcut(Input::InputRouter &router, const Input::InputContextToken &context,
                                                      const WorkspaceSceneShortcutTarget target) {
        const auto pressed = [&](const char *id) {
            return router.ReadAction(context, Input::ActionId{id}).pressed;
        };
        if (target == WorkspaceSceneShortcutTarget::PCGGraph) {
            if (pressed(kActionDelete))
                return WorkspaceSelectionShortcut::DeleteGraphSelection;
            return {};
        }

        constexpr std::array tools{std::pair{kActionToolSelect, EditorTransformTool::Select},
                                   std::pair{kActionToolMove, EditorTransformTool::Move},
                                   std::pair{kActionToolRotate, EditorTransformTool::Rotate},
                                   std::pair{kActionToolScale, EditorTransformTool::Scale}};
        for (const auto &[action, tool] : tools) {
            if (pressed(action))
                return tool;
        }
        if (target == WorkspaceSceneShortcutTarget::ObjectSelection) {
            if (pressed(kActionDuplicate))
                return WorkspaceSelectionShortcut::DuplicateObject;
            if (pressed(kActionDelete))
                return WorkspaceSelectionShortcut::DeleteObject;
        }
        return {};
    }
}  // namespace Horo::Editor
