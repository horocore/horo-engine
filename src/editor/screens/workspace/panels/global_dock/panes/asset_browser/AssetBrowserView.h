#pragma once

/** @file AssetBrowserView.h @brief Borrowed presentation state for the Asset Browser grid and toolbar. */

#include "editor/screens/workspace/ai/RecentAiAsset.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserTransfer.h"

#include <span>
#include <string_view>

namespace Horo {
    struct ErrorCodeDescriptor;
}

namespace Horo::Editor {
    struct AssetSceneDropFence;
    struct ContentBrowserDirectory;

    /** @brief Borrowed values for a single draw. The workspace owns directory and command admission. */
    struct AssetBrowserView final {
        const ContentBrowserDirectory &directory;
        const ContentBrowserClipboardState &clipboard;
        const AssetSceneDropFence &dropFence;
        const ErrorCodeDescriptor &migrationRequired;
        std::span<const RecentAiAsset> recentAiAssets;
        std::string_view operationError;
        std::uint64_t taskCatalogRevision{};
        bool canNavigateBack{};
        bool canNavigateForward{};
        bool canCreateQuery{};
        bool canCreateBlackboard{};
        bool canCreateSequence{};
        bool canCreateStateMachine{};
        bool canCreateTask{};
        bool canCreateQueryTree{};
    };
}  // namespace Horo::Editor
