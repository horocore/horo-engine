#pragma once

#include "../AssetBrowserCommand.h"

#include <cstddef>
#include <vector>

namespace Horo::Editor {
    struct EditorGuiContext;
    class AssetBrowserInteractionSession;
    struct ContentBrowserEntry;
    struct AssetBrowserView;

    /** @brief Draws actions for the Asset Browser background. */
    void DrawAssetBrowserBackgroundActions(const AssetBrowserView &viewModel, AssetBrowserInteractionSession &interactionSession,
                                           const AssetBrowserCommandSink &emit, const EditorGuiContext &context);

    /** @brief Draws actions for one Asset Browser entry. */
    void DrawAssetBrowserEntryActions(const ContentBrowserEntry &entry, const AssetBrowserView &viewModel,
                                      AssetBrowserInteractionSession &interactionSession, const AssetBrowserCommandSink &emit,
                                      const EditorGuiContext &context);

    /** @brief Reduces Asset Browser keyboard shortcuts to semantic commands. */
    void HandleAssetBrowserShortcuts(const std::vector<std::size_t> &visibleEntries, const AssetBrowserView &viewModel,
                                     AssetBrowserInteractionSession &interactionSession, const AssetBrowserCommandSink &emit);
}  // namespace Horo::Editor
