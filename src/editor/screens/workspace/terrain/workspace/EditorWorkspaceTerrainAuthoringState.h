#pragma once

/** @file EditorWorkspaceTerrainAuthoringState.h @brief Private owner-lane state for Terrain authoring. */

#include "Horo/Application/TerrainAuthoringAssets.h"
#include "Horo/Application/TerrainAuthoringCookControl.h"
#include "Horo/Assets/AssetRegistryRevision.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "editor/core/project_model/EditorViewportCamera.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"

#include <memory>
#include <optional>

namespace Horo::Editor {
    /** @brief Owns one workspace's Terrain preview and publication state. Host factories outlive the workspace. */
    struct EditorWorkspaceController::TerrainAuthoringState final {
        TerrainAuthoringState(const Application::TerrainAuthoringCookFactory *cook,
                              const Application::TerrainAuthoringAssetFactory *assets) noexcept
            : cookFactory(cook), assetFactory(assets) {}

        const Application::TerrainAuthoringCookFactory *const cookFactory;
        const Application::TerrainAuthoringAssetFactory *const assetFactory;
        std::optional<EditorViewportCamera> priorSceneCamera; /**< Captured once per Terrain focus interval. */
        std::optional<Application::TerrainAuthoringCookSession> cookSession;
        std::shared_ptr<Application::TerrainAuthoringCookCompletion> cookReceipt;
        std::optional<Application::TerrainAuthoringCookFence> cookFence;
        DocumentInstanceId cookDocument;
        bool cookAdoption{};
        Assets::AssetRegistryRevision cookRegistry;
    };
}  // namespace Horo::Editor
