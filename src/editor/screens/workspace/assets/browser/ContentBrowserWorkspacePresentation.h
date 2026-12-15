#pragma once

/** @file ContentBrowserWorkspacePresentation.h @brief Owned Content Browser values published by the workspace. */

#include "ContentBrowserProjection.h"
#include "ContentBrowserTransfer.h"
#include "editor/screens/workspace/ai/RecentAiAsset.h"

#include <vector>

namespace Horo::Editor {
    /** @brief Directory, history and clipboard values borrowed by the Asset Browser for one draw. */
    struct ContentBrowserWorkspacePresentation final {
        ContentBrowserDirectory directory;
        std::vector<RecentAiAsset> recentAiAssets;
        ContentBrowserClipboardState clipboard;
        bool canNavigateBack{};
        bool canNavigateForward{};
        bool canCreateSequence{};
    };
}  // namespace Horo::Editor
