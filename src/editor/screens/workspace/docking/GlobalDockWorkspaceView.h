#pragma once

/** @file GlobalDockWorkspaceView.h @brief Adapts the workspace frame to the built-in dock panes. */

#include "BuildDiagnosticNavigation.h"

namespace Horo::Editor {
    class AssetBrowserPane;
    struct EditorWorkspaceViewCommandData;
    struct GlobalDockPaneDrawContext;

    /** @brief Draws the Asset Browser using the workspace's current directory and authoring projection.
     * @param pane Attached Asset Browser.
     * @param context Borrowed workspace frame and command output.
     */
    void DrawWorkspaceAssetBrowser(AssetBrowserPane &pane, const GlobalDockPaneDrawContext &context);

    /** @brief Stages a selected Build Output destination while preserving other frame output.
     * @param navigation Selected destination, consumed when it owns a native source path.
     * @param command Workspace command output.
     */
    void ApplyBuildOutputNavigation(BuildOutputNavigation &&navigation, EditorWorkspaceViewCommandData &command);
}  // namespace Horo::Editor
