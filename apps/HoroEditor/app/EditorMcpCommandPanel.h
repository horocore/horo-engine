#pragma once

/** @file EditorMcpCommandPanel.h @brief Local operator entry point for project MCP commands. */

#include "Horo/Editor/IWorkspacePanel.h"

#include <memory>
#include <string_view>

namespace Horo::Input {
    class InputRouter;
}

namespace Horo::Editor::Theme {
    struct Fonts;
}

namespace Horo::Editor {
    class EditorMcpWorkspaceHost;

    /** @brief Editor command presentation with an owner-lane update independent of drawing. */
    class EditorMcpCommandPanel : public IWorkspacePanel {
    public:
        /** @brief Attaches the command surface to an admitted project and its input owner. */
        virtual void Attach(std::string_view project, Input::InputRouter *input) = 0;
        /** @brief Releases presentation focus and retires any panel-local review. */
        virtual void Hide() = 0;
        /** @brief Advances transport and command results, including while the panel is hidden. */
        virtual void Pump() = 0;
        /** @brief Draws the command surface using only frame-local presentation resources. */
        virtual void Draw(const ImVec2 &size, const ILocalizationService &locale, const Theme::Fonts &fonts) = 0;

        void OnAttach(PanelContext &context) final;

        void OnPresentationHidden(EditorWorkspaceViewCommandData &) final {
            Hide();
        }

        void DrawPanel(const ImVec2 &, const ImVec2 &size, const EditorWorkspaceViewModel &, EditorWorkspaceViewCommandData &,
                       const EditorGuiContext &context) final;

    protected:
        using IWorkspacePanel::IWorkspacePanel;
    };

    /** @brief Creates the editor's local MCP command panel. @param host Borrowed workspace command owner.
     * @return Panel with no active client until the operator explicitly opens one.
     */
    [[nodiscard]] std::shared_ptr<EditorMcpCommandPanel> MakeEditorMcpCommandPanel(EditorMcpWorkspaceHost &host);
}  // namespace Horo::Editor
