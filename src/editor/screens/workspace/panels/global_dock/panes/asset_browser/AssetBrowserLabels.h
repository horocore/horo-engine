#pragma once

/** @file AssetBrowserLabels.h @brief Localization used by Asset Browser content and dialogs. */

#include "Horo/Editor/Localization/LocalizedGui.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserProjection.h"

namespace Horo::Editor {
    inline constexpr GuiLocalizationScope AssetBrowserText{"workspace.content_browser"};

    /** @brief Resolves the root label from its typed identity. */
    [[nodiscard]] constexpr const char *AssetBrowserRootLabel(const ContentBrowserRootKind kind) noexcept {
        return kind == ContentBrowserRootKind::Assets ? "location.assets" : "location.native_sources";
    }
}  // namespace Horo::Editor
