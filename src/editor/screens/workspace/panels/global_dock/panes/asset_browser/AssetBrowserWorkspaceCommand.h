#pragma once

/** @file AssetBrowserWorkspaceCommand.h @brief Adapts the Asset Browser request to workspace routing. */

#include "AssetBrowserCommand.h"

namespace Horo::Editor {
    struct EditorWorkspaceViewCommandData;

    /** @brief Moves one Asset Browser request to the corresponding existing workspace route.
     * @param command Request emitted by the Asset Browser.
     * @return Workspace command containing the original request evidence.
     */
    [[nodiscard]] EditorWorkspaceViewCommandData ToWorkspaceCommand(AssetBrowserCommand command);

    /** @brief Applies one grid or toolbar request in the order it was emitted.
     * @param command Request emitted by the Asset Browser.
     * @param workspace Frame command data, including any independently queued menu invocation.
     */
    void ApplyAssetBrowserCommand(AssetBrowserCommand command, EditorWorkspaceViewCommandData &workspace);
}  // namespace Horo::Editor
