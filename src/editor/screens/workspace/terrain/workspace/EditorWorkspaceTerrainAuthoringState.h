#pragma once

/** @file EditorWorkspaceTerrainAuthoringState.h @brief Private owner-lane state for Terrain authoring. */

#include "Horo/Application/TerrainAuthoringAssets.h"
#include "Horo/Application/TerrainAuthoringCookControl.h"
#include "Horo/Assets/AssetRegistryRevision.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"

#include <memory>
#include <optional>

namespace Horo::Editor {
    /** @brief Owns one workspace's publication and cook adoption state. Host factories outlive this workspace. */
    struct EditorWorkspaceController::TerrainAuthoringState final {
        TerrainAuthoringState(const Application::TerrainAuthoringCookFactory *cook,
                              const Application::TerrainAuthoringAssetFactory *assets) noexcept
            : cookFactory(cook), assetFactory(assets) {}

        const Application::TerrainAuthoringCookFactory *const cookFactory;
        const Application::TerrainAuthoringAssetFactory *const assetFactory;
        std::optional<Application::TerrainAuthoringCookSession> cookSession;
        std::shared_ptr<Application::TerrainAuthoringCookCompletion> cookReceipt;
        std::optional<Application::TerrainAuthoringCookFence> cookFence;
        DocumentInstanceId cookDocument;
        bool cookAdoption{};
        Assets::AssetRegistryRevision cookRegistry;
    };
}  // namespace Horo::Editor
