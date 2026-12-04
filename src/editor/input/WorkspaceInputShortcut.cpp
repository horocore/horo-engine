#include "WorkspaceInputShortcut.h"

#include "EditorInputActions.h"

namespace Horo::Editor {
    namespace {
        /** @brief Reads Save first, followed by Redo and Undo when the surface allows history. */
        [[nodiscard]] std::optional<WorkspaceHistoryShortcut> ReadHistory(Input::InputRouter &router,
                                                                          const Input::InputContextToken &context,
                                                                          const bool allowHistory) {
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
    }  // namespace

    /** @copydoc ReadWorkspaceInputShortcut */
    WorkspaceInputShortcut ReadWorkspaceInputShortcut(Input::InputRouter &router, const Input::InputContextToken &context,
                                                       const WorkspaceShortcutContext &focus) {
        const bool allowWorkspaceEditing = !focus.textInputOwned && !focus.popupOpen;
        if (const auto history = ReadHistory(router, context, allowWorkspaceEditing))
            return *history;
        if (!allowWorkspaceEditing || !focus.sceneTarget)
            return {};
        return std::visit([](const auto action) -> WorkspaceInputShortcut { return action; },
                          ReadWorkspaceSceneShortcut(router, context, *focus.sceneTarget));
    }
}  // namespace Horo::Editor
