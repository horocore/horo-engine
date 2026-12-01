#pragma once

/** @file EditorWorkspacePrefabHierarchyState.h @brief Retained source captures for a workspace hierarchy and drop gesture. */

#include "Horo/Assets/AssetSourceTypes.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/assets/AssetSceneDrop.h"
#include "editor/screens/workspace/assets/AssetViewportPlacement.h"
#include "editor/screens/workspace/prefab/hierarchy/PrefabHierarchySources.h"

#include <optional>

namespace Horo::Editor {
    /** @brief Owner-lane captures for the published hierarchy and its disposable drop preview. */
    struct EditorWorkspaceController::PrefabHierarchyState final {
        /** @brief Source-qualified gesture with owned mesh leases and no project writer lease. */
        struct Drop final {
            AssetSceneDropFence fence;
            Assets::AssetId asset;
            Assets::AssetRegistryRevision registry;
            PrefabHierarchySources sources;
            PrefabDropGeometry geometry;
            Assets::AssetSourceIdentity projectMetadata;
        };

        std::optional<PrefabHierarchySources> sources;
        std::optional<Drop> drop;
    };
}  // namespace Horo::Editor
