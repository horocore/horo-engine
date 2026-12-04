#pragma once

/** @file AssetSceneDropFence.h @brief Scene identity captured at asset drag start. */

#include "Horo/Assets/AssetId.h"
#include "editor/core/document/EditorDocumentRevision.h"

#include <cstdint>

namespace Horo::Editor {
    /** @brief Exact workspace opening and scene state at drag start; never reconstructed from the drop target. */
    struct AssetSceneDropFence final {
        Assets::AssetId session;
        DocumentRevision revision;
        std::uint64_t replacementEpoch{};
        [[nodiscard]] bool operator==(const AssetSceneDropFence &) const noexcept = default;
    };
}  // namespace Horo::Editor
