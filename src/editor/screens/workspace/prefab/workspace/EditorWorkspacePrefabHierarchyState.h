#pragma once

/** @file EditorWorkspacePrefabHierarchyState.h @brief Workspace-owned Prefab source capture, gestures and compensation. */

#include "Horo/Assets/AssetSourceIdentity.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/assets/AssetSceneDropFence.h"
#include "editor/screens/workspace/assets/AssetViewportPlacement.h"
#include "editor/screens/workspace/prefab/assets/PrefabApplyRecovery.h"
#include "editor/screens/workspace/prefab/hierarchy/PrefabHierarchySourceCapture.h"
#include "editor/screens/workspace/prefab/hierarchy/PrefabHierarchySources.h"

#include <array>
#include <optional>

namespace Horo::Editor {
    /** @brief Workspace-lifetime owner for the Prefab hierarchy and its private operation state. */
    struct EditorWorkspaceController::PrefabHierarchyState final {
        explicit PrefabHierarchyState(const PrefabHierarchySourceCapture &capture) : sourceCapture(capture) {}

        /** @brief Source-qualified gesture with owned mesh leases and no project writer lease. */
        struct Drop final {
            AssetSceneDropFence fence;
            Assets::AssetId asset;
            Assets::AssetRegistryRevision registry;
            PrefabHierarchySources sources;
            PrefabDropGeometry geometry;
            Assets::AssetSourceIdentity projectMetadata;
        };

        const PrefabHierarchySourceCapture sourceCapture;
        std::optional<PrefabHierarchySources> sources;
        std::optional<Drop> drop;
        std::array<std::optional<PrefabApplyRecovery>, 2> applyRecovery; /**< Fixed compensation slots for the Prefab and Scene. */
    };
}  // namespace Horo::Editor
