#pragma once

/** @file ContentBrowserTransfer.h @brief Project-local clipboard and direct asset transfer data. */

#include <cstdint>
#include <string>

namespace Horo::Editor {
    /** @brief Pending project-local Content Browser clipboard operation. */
    enum class ContentBrowserClipboardMode : std::uint8_t {
        None,
        Copy,
        Move
    };

    /** @brief Read-only projection of the controller-owned Content Browser clipboard. */
    struct ContentBrowserClipboardState {
        ContentBrowserClipboardMode mode{ContentBrowserClipboardMode::None};
        std::string absoluteSourcePath;
    };

    /** @brief Operation selected for a direct Content Browser asset transfer. */
    enum class ContentBrowserTransferMode : std::uint8_t {
        Copy,
        Move
    };

    /** @brief Absolute source and destination carried by a Content Browser drag/drop request. */
    struct ContentBrowserAssetTransferRequest {
        std::string absoluteSourcePath;
        std::string absoluteDestinationDirectory;
        ContentBrowserTransferMode mode{ContentBrowserTransferMode::Move};
    };
}  // namespace Horo::Editor
