#pragma once

#include "../AssetBrowserCommand.h"

struct ImVec2;

namespace Horo::Editor {
    class AssetBrowserCardRenderer;
    class AssetBrowserInteractionSession;
    struct EditorGuiContext;
    struct AssetBrowserView;

    /** @brief Draws the Asset Browser toolbar, status, grid, drag/drop, and actions. */
    void DrawAssetBrowserGrid(const ImVec2 &contentOrigin, float contentWidth, const AssetBrowserView &viewModel,
                              const AssetBrowserCommandSink &emit, const EditorGuiContext &context,
                              AssetBrowserInteractionSession &interactionSession, AssetBrowserCardRenderer &cardRenderer);
}  // namespace Horo::Editor
