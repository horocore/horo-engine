#pragma once

#include "Horo/Assets/AssetPreviewService.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"

#include <cstdint>
#include <optional>
#include <string>

namespace Horo::Editor {
    /** @brief Tracks a source preview request for the active browser generation. */
    struct EditorWorkspaceController::PendingContentBrowserPreview {
        std::string absolutePath;
        std::uint64_t generation{};
        Assets::AssetPreviewRequest request;
        std::optional<Assets::AssetPreviewHandle> handle;
    };
}  // namespace Horo::Editor
