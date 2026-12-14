#pragma once

/** @file EditorWorkspaceDependencies.h @brief Host composition inputs for one editor workspace. */

#include "EditorWorkspaceHostServices.h"
#include "Horo/AI/LatticeQueryAuthoringFactory.h"
#include "Horo/AI/QueryContextProviderAccess.h"
#include "Horo/Application/GameplayBuildRequest.h"
#include "Horo/Application/GameplayTestEnvironment.h"
#include "Horo/Application/TerrainAuthoringAssets.h"
#include "Horo/Application/TerrainAuthoringCookControl.h"
#include "Horo/Scene/TriggerVolumeBinding.h"
#include "editor/gameplay/host/EditorPlaySceneComposition.h"
#include "editor/screens/workspace/prefab/document/EditorPrefabStage.h"
#include "editor/screens/workspace/prefab/hierarchy/PrefabHierarchySourceCapture.h"

#include <memory>
#include <optional>

namespace Horo {
    class ConfigurationService;
    class DurableFileSystem;
    class EngineDataBus;
    class JobSystem;
}  // namespace Horo

namespace Horo::AI {
    class QuerySchemaRegistry;
}

namespace Horo::Application {
    class GameplayBuildService;
    class GameplayTestService;
    class NetworkDebuggerService;
}  // namespace Horo::Application

namespace Horo::Extensions {
    class EditorInspectorHost;
    class ScriptModuleHostServices;
}  // namespace Horo::Extensions

namespace Horo::Gameplay {
    class GameModuleRetirementQueue;
}

namespace Horo::Editor {
    struct CollisionActivationEvidence;
    struct CollisionInventoryEvidence;
    struct EditorInspectionPhysics;
    class EditorPlaySaveRetirement;
    struct EnvironmentQueryPreviewNavigation;
    struct EnvironmentQueryPreviewPhysics;
    class IAudioComponentPreview;
    class ILocalizationService;
    class ProjectMutationCoordinator;
    class UiInspectorResources;

    /** @brief Host-owned collision evidence borrowed for the workspace lifetime. Null members mean unavailable. */
    struct EditorWorkspaceCollisionEvidence {
        CollisionInventoryEvidence *inventory{};
        CollisionActivationEvidence *activation{};
        const EditorPreviewCollisionReceiptSource *previewReceipt{};
    };

    /** @brief Explicit gameplay build, play-scene and module-retirement services captured by the application host. */
    struct EditorWorkspaceGameplayServices {
        Application::GameplayBuildService *builds{};
        Application::GameplayBuildEnvironment environment{};
        Application::GameplayTestService *tests{};
        Application::GameplayTestEnvironment testEnvironment{};
        std::shared_ptr<Gameplay::GameModuleRetirementQueue> retirements;
        std::shared_ptr<EditorPlaySaveRetirement> saveRetirement;
        std::shared_ptr<Extensions::ScriptModuleHostServices> moduleScripts;
        EditorPlaySceneFactory sceneFactory{};             /**< Host composition capturing the selected native and asset authorities. */
        const ConfigurationService *assistConfiguration{}; /**< Process authority outliving the workspace. */
    };

    /** @brief Explicit host composition for prefab source capture and isolated authoring previews. */
    struct EditorWorkspacePrefabServices {
        PrefabHierarchySourceCapture sources;
        EditorPrefabStageFactory stageFactory;
    };

    /** @brief Host presentation routes for validated source opens and diagnostic locations. Empty callbacks retain workspace defaults. */
    struct EditorWorkspaceSourceNavigation {
        SourceOpenNavigator sourceOpenNavigator{};
        DiagnosticSourceNavigator diagnosticSourceNavigator{};
        BuildOutputStore *diagnosticOutput{}; /**< Borrowed process output store, outliving the workspace. */
    };

    /**
     * @brief Optional host-composed services. Value groups preserve borrowed/shared lifetimes and defaults.
     * @details Hosts pass these inputs to workspace construction. The shared jobs capability serves PCG, previews, watching and bake.
     */
    struct EditorWorkspaceDependencies {
        EditorWorkspaceAssetServices assets{};
        EditorWorkspaceWorldServices world{};
        EditorWorkspaceWorldBakeServices worldBake{};
        UiInspectorResources *uiInspectorResources{}; /**< Actual host resource publisher, outliving the workspace. */
        EditorWorkspaceCollisionEvidence collision{};
        ProjectMutationCoordinator *mutations{};
        DurableFileSystem *durableFiles{};
        JobSystem *jobs{}; /**< Shared by PCG, asset previews, source watching and world bake. */
        EditorWorkspaceSourceNavigation sourceNavigation{};
        EditorWorkspaceGameplayServices gameplay{};
        const ILocalizationService *localization{};
        EngineDataBus *engineEvents{};
        Application::NetworkDebuggerService *networkDebugger{};
        Extensions::EditorInspectorHost *inspectorHost{}; /**< Borrowed host, outliving this workspace. */
        IAudioComponentPreview *audioPreview{};           /**< Explicit output capability. Null means unavailable. */
        EditorWorkspacePrefabServices prefab;             /**< Explicit authoring composition supplied by the host. */
        EditorWorkspaceProceduralServices procedural;
        std::optional<SceneSource::TriggerVolumeConversionContext>
            triggerBinding; /**< Immutable project capture. Null composition may omit it. */
        const Application::TerrainAuthoringCookFactory *terrainCook{};
        const Application::TerrainAuthoringAssetFactory *terrainAssets{};
        AI::LatticeQueryAuthoringFactory latticeQueryFactory{};
        const AI::QuerySchemaRegistry *querySchema{}; /**< Application-owned immutable descriptor registry. */
        AI::QueryContextProviderAccess queryContextAccess;
        const EnvironmentQueryPreviewPhysics *queryPreviewPhysics{};
        const EnvironmentQueryPreviewNavigation *queryPreviewNavigation{};
        const EditorInspectionPhysics *inspectionPhysics{};
    };
}  // namespace Horo::Editor
