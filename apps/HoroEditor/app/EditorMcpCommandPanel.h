#pragma once

/** @file EditorMcpCommandPanel.h @brief Local operator entry point for project MCP commands. */

#include "Horo/Editor/IWorkspacePanel.h"

#include <memory>

namespace Horo::Editor {
    class EditorMcpWorkspaceHost;

    /** @brief Editor command presentation with an owner-lane update independent of drawing. */
    class EditorMcpCommandPanel : public IWorkspacePanel {
    public:
        /** @brief Advances transport and command results, including while the panel is hidden. */
        virtual void Pump() = 0;

    protected:
        using IWorkspacePanel::IWorkspacePanel;
    };

    /** @brief Creates the editor's local MCP command panel. @param host Borrowed workspace command owner.
     * @return Panel with no active client until the operator explicitly opens one.
     */
    [[nodiscard]] std::shared_ptr<EditorMcpCommandPanel> MakeEditorMcpCommandPanel(EditorMcpWorkspaceHost &host);
}  // namespace Horo::Editor
