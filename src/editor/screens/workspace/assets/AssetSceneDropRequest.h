#pragma once

/** @file AssetSceneDropRequest.h @brief Accepted hierarchy or viewport asset placement. */

#include "Horo/Math/SceneMath.h"
#include "Horo/Scene/SceneObjectId.h"
#include "editor/core/document/EditorDocumentRevision.h"
#include "editor/screens/workspace/assets/AssetSceneDropFence.h"

#include <cstdint>
#include <optional>
#include <string>

namespace Horo::Editor {
    /** @brief Destination semantics shared by viewport and hierarchy adapters. */
    enum class AssetSceneDropTarget : std::uint8_t {
        Viewport,
        HierarchyRoot,
        HierarchyChild,
        HierarchySibling,
    };

    /** @brief Controller command payload produced by one accepted asset drop. */
    struct AssetSceneDropRequest {
        std::string assetId;
        std::string assetType;
        std::string absoluteAssetPath; /**< Canonical source path copied from the drag payload. */
        std::optional<SceneSource::SceneObjectId> parent;
        AssetSceneDropTarget target{AssetSceneDropTarget::HierarchyRoot};
        float normalizedX{0.5F};
        float normalizedY{0.5F};
        float aspect{1.0F};
        Math::ClipDepthRange depthRange{Math::ClipDepthRange::NegativeOneToOne};
        DocumentRevision documentRevision{};
        AssetSceneDropFence fence;
    };
}  // namespace Horo::Editor
