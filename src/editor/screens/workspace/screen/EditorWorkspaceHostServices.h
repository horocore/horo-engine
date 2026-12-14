#pragma once

/** @file EditorWorkspaceHostServices.h @brief Private inert value groups for the workspace composition root. */

#include "EditorWorkspaceHostPorts.h"
#include "Horo/Assets/AssetId.h"

#include <memory>

namespace Horo {
    class OperationStore;
    class BuildOutputStore;
}  // namespace Horo

namespace Horo::Assets {
    class AssetRegistry;
    class IAssetRegistrySource;
    class AssetImporterCatalogSnapshot;
}  // namespace Horo::Assets

namespace Horo::Application {
    struct WorldBakeDependencySource;
    struct WorldBakeProjectCapture;
}  // namespace Horo::Application

namespace Horo::Platform {
    class IProjectReadFiles;
}

namespace Horo::PCG {
    class IPCGGraphSourceMigrator;
}

namespace Horo::Editor {
    class PartitionedWorldWorkspace;
    struct PCGEditorCatalog;
    struct PCGPreviewInputs;
    struct WorldStreamingPreviewRuntimePolicy;
    class WorldStreamingPreviewHost;

    /** @brief Explicit procedural source catalog, optional migrator and detached preview inputs. */
    struct EditorWorkspaceProceduralServices {
        const PCG::IPCGGraphSourceMigrator *migrator{};
        std::shared_ptr<const PCGEditorCatalog> catalog;
        const PCGPreviewInputs *previewInputs{}; /**< Borrowed until the workspace copies the recipe during construction. */
    };

    /** @brief Host asset catalog inputs; the registry and importer publisher outlive the workspace. */
    struct EditorWorkspaceAssetServices {
        Assets::AssetRegistry *mutableAssetRegistry{};
        std::shared_ptr<const Assets::IAssetRegistrySource> source;
        const Assets::AssetImporterCatalogSnapshot *importerCatalog{};
        AssetImporterCatalogAcquisition acquireImporters;
    };

    /** @brief One document incarnation and its explicit canonical world/source and preview owners. */
    struct EditorWorkspaceWorldServices {
        PartitionedWorldWorkspace *partitionedWorld{};                  /**< Borrowed host-owned canonical world; outlives this session. */
        std::shared_ptr<const Platform::IProjectReadFiles> sourceFiles; /**< Retained project root; no draw-path I/O. */
        Assets::AssetId documentSessionOwner; /**< Host-issued never-reused workspace incarnation; no ambient generation. */
        const WorldStreamingPreviewRuntimePolicy *streamingPreviewPolicy{};
        WorldStreamingPreviewHost *streamingPreview{}; /**< Borrowed application-owned capture bridge; outlives this workspace. */
    };

    /** @brief World-bake stores and immutable project/dependency captures; the shared job system stays outside this group. */
    struct EditorWorkspaceWorldBakeServices {
        OperationStore *operations{};
        BuildOutputStore *output{};
        const Application::WorldBakeProjectCapture *project{};        /**< Read and copied only during workspace construction. */
        const Application::WorldBakeDependencySource *dependencies{}; /**< Optional default capture, copied during construction. */
    };

}  // namespace Horo::Editor
