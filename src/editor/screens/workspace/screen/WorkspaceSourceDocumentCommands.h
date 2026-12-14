#pragma once

/** @file WorkspaceSourceDocumentCommands.h @brief Routes active document actions through the workspace owner. */

#include <memory>

namespace Horo::Input {
    class InputRouter;
    class InputContextToken;
}  // namespace Horo::Input

namespace Horo::Editor {
    enum class EditorMenuAction;
    struct EditorGuiContext;
    class EditorModalHost;
    class EditorWorkspaceController;
    struct EditorWorkspaceViewCommandData;
}  // namespace Horo::Editor

namespace Horo::Editor::WorkspaceScreenDetail {
    /** @brief Routes source document commands and fences delayed close decisions to the workspace session. */
    class WorkspaceSourceDocumentCommands final {
    public:
        /** @brief Starts the close-decision lifetime after controller preparation. */
        void BeginSession();
        /** @brief Expires delayed close decisions before the controller is retired. */
        void EndSession();
        /** @brief Routes the active document's Save, Undo or Redo before scene fallback. */
        bool HandleMenuAction(EditorWorkspaceController *controller, EditorMenuAction action) const;
        /** @brief Opens confirmation for the exact dirty document revision named by the command. */
        bool OpenCloseModal(EditorWorkspaceController &controller, const EditorWorkspaceViewCommandData &command,
                            EditorModalHost &modalHost, const EditorGuiContext &context);
        /** @brief Routes this frame's input through the borrowed workspace owner and input context. */
        void RouteInput(Input::InputRouter &router, const Input::InputContextToken &inputContext,
                        const EditorWorkspaceController &controller, EditorWorkspaceViewCommandData &command) const;

    private:
        std::shared_ptr<const void> closeLifetime_;
    };
}  // namespace Horo::Editor::WorkspaceScreenDetail
