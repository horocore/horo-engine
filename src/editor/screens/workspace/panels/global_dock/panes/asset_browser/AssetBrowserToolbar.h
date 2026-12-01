#pragma once

#include "./AssetBrowserCommand.h"

struct ImVec2;

namespace Horo::Editor {
    struct EditorGuiContext;
    struct AssetBrowserInteractionState;
    struct AssetBrowserView;

    /**
     * @brief Draws Asset Browser navigation, breadcrumbs, search, filtering, and sorting.
     * @param position Absolute screen position of the toolbar.
     * @param availableWidth Width available to the complete toolbar.
     * @param viewModel Read-only workspace projection.
     * @param emit Command sink for navigation actions.
     * @param state Cross-frame Asset Browser presentation state.
     * @param context Editor GUI services and theme.
     */
    void DrawAssetBrowserToolbar(const ImVec2 &position, float availableWidth, const AssetBrowserView &viewModel,
                                 const AssetBrowserCommandSink &emit, AssetBrowserInteractionState &state, const EditorGuiContext &context);
}  // namespace Horo::Editor
