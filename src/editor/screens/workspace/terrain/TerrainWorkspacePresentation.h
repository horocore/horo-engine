#pragma once

/** @file TerrainWorkspacePresentation.h @brief Published Terrain documents, selection and cook status. */

#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Foundation/Result.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace Horo::Application {
    struct TerrainAuthoringAssetCreated;
    struct TerrainAuthoringCookCompletion;
}  // namespace Horo::Application

namespace Horo::Editor {
    struct EditorViewportCamera;
    struct EditorWorkspaceViewModel;
    class TerrainDocumentHost;
    struct TerrainToolSelection;

    /** @brief Terrain projection owned by the workspace and read synchronously by its surfaces. */
    struct TerrainWorkspacePresentation final {
        std::vector<std::shared_ptr<const TerrainDocumentHost>> terrainDocuments;
        std::shared_ptr<const TerrainDocumentHost> terrainPaletteDocument;
        std::shared_ptr<const TerrainToolSelection> terrainToolSelection;
        bool terrainCookAvailable{};
        bool terrainCookRunning{};
        bool terrainCookCurrent{};
        bool terrainAssetCreationAvailable{};
        std::uint64_t terrainCookEpoch{};
        DocumentInstanceId terrainCookDocument;
        std::shared_ptr<const Application::TerrainAuthoringCookCompletion> terrainCookOutcome;
        std::shared_ptr<const Application::TerrainAuthoringAssetCreated> terrainAssetCreationOutcome;
        std::optional<Error> terrainDocumentError;
    };

    /** @brief Terrain and shared viewport values borrowed for one synchronous panel update. */
    struct TerrainWorkspaceProjection final {
        const TerrainWorkspacePresentation &terrain;
        const EditorViewportCamera &camera;
        bool editingAllowed{}; /**< The workspace has no active Play session. */
    };

    /** @brief Projects Terrain panel inputs from the current workspace publication.
     * @param view Workspace presentation that owns the borrowed data.
     * @return Synchronous panel inputs valid until the workspace changes.
     */
    [[nodiscard]] TerrainWorkspaceProjection ProjectTerrainWorkspace(const EditorWorkspaceViewModel &view) noexcept;
}  // namespace Horo::Editor
