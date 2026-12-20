#pragma once

#include "Horo/Assets/AssetId.h"
#include "Horo/Assets/AssetRegistryRevision.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Foundation/OperationId.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Math/SceneMath.h"
#include "Horo/Scene/SceneObjectId.h"
#include "editor/core/document/EditorDocumentRevision.h"
#include "editor/core/project_model/EditorViewportCamera.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Horo::AI {
    class DecisionAssetValidationReport;
    class EnvironmentQueryAsset;
    struct QueryDebugSnapshot;
    struct DecisionGraphSource;
    class QuerySchemaRegistry;
}  // namespace Horo::AI

namespace Horo::Application {
    struct BlackboardUsageReview;
}  // namespace Horo::Application

namespace Horo::Gameplay {
    struct BehaviorDescriptor;
}

namespace Horo::Physics {
    class SurfaceCatalogSnapshot;
}

namespace Horo::Editor {
    struct AgentSceneReviewView;
    struct AssetSceneDropFence;
    struct PCGEditorCatalog;
    struct PCGWorkspaceDocument;
    struct SceneObject;
    struct ColliderEditTarget;
    struct ColliderPresentation;
    struct ContentBrowserWorkspacePresentation;
    struct DocumentRecoveryRecord;
    enum class EditorPlayState : std::uint8_t;
    enum class EditorPlayViewSource;
    enum class EditorTransformSpace;
    enum class EditorTransformTool;
    struct InspectorProviderApproval;
    struct NavigationDefinitionSnapshot;
    struct PhysicsMaterialChoice;
    struct PhysicsProfileChoice;
    struct PhysicsQueryChannelChoice;
    struct PlayWorkspaceInspection;
    struct ReplicationInspectorProjection;
    struct PrefabCreationOutcome;
    struct PrefabDocumentSnapshot;
    struct PrefabHierarchyProjection;
    struct PrefabHierarchyTarget;
    enum class PrefabApplyRecoveryNotice : std::uint8_t;
    struct SceneTransactionContext;
    struct SequenceWorkspaceDocument;
    struct SourceWorkspacePresentation;
    struct TerrainWorkspacePresentation;
    struct UiCanvasWorkspaceDocument;
    struct ViewportLightPresentation;
    struct WorkspaceAiPresentation;
    struct WorldWorkspacePresentation;
    struct WorkspaceAudioPreviewPresentation;
    struct WorkspaceDocumentTab;
    struct WorkspaceDockLayoutState;
    struct WorkspaceLayout;
    class WorkspacePanelPresentation;

    struct PrefabApplyRecoveryCandidate;

    struct TerrainToolCommand;
    struct NavigationDefinitionEditorState;

    struct NavigationDefinitionEditorTab final {
        DocumentIdentity identity;
        Assets::AssetId asset;
        std::shared_ptr<NavigationDefinitionEditorState> editor;
    };

    struct EditorWorkspaceViewModel {  // NOSONAR(cpp:S1820) Comprehensive workspace presentation model
        using AgentSceneReviewView = Horo::Editor::AgentSceneReviewView;

        EditorWorkspaceViewModel();
        ~EditorWorkspaceViewModel();
        EditorWorkspaceViewModel(const EditorWorkspaceViewModel &);
        EditorWorkspaceViewModel(EditorWorkspaceViewModel &&);
        EditorWorkspaceViewModel &operator=(const EditorWorkspaceViewModel &);
        EditorWorkspaceViewModel &operator=(EditorWorkspaceViewModel &&);

        /** @brief Borrows this model's source presentation for workspace publication. */
        [[nodiscard]] SourceWorkspacePresentation &Source() noexcept;

        /** @brief Borrows this model's source presentation for a synchronous read. */
        [[nodiscard]] const SourceWorkspacePresentation &Source() const noexcept;

        /** @brief Borrows the current Scene review until the next review change, or returns null when none is active. */
        [[nodiscard]] const AgentSceneReviewView *SceneReview() const noexcept;

        /** @brief Borrows the review value for publication and retirement on the workspace lane. */
        [[nodiscard]] std::optional<AgentSceneReviewView> &EditSceneReview() noexcept;

        /** @brief Borrows the directory, history and clipboard for workspace publication. */
        [[nodiscard]] ContentBrowserWorkspacePresentation &ContentBrowser() noexcept;

        /** @brief Borrows the directory, history and clipboard for a synchronous read. */
        [[nodiscard]] const ContentBrowserWorkspacePresentation &ContentBrowser() const noexcept;

        /** @brief Borrows Play inspection storage for publication on the workspace lane. */
        [[nodiscard]] PlayWorkspaceInspection &PlayInspection() noexcept;

        /** @brief Borrows the current Play inspection until the next workspace publication. */
        [[nodiscard]] const PlayWorkspaceInspection &PlayInspection() const noexcept;

        /** @brief Borrows Scene Audio preview storage for publication on the workspace lane. */
        [[nodiscard]] WorkspaceAudioPreviewPresentation &AudioPreview() noexcept;

        /** @brief Borrows the current Scene Audio preview during synchronous presentation. */
        [[nodiscard]] const WorkspaceAudioPreviewPresentation &AudioPreview() const noexcept;

        /** @brief Borrows the asset placement fence for publication on the workspace lane. */
        [[nodiscard]] AssetSceneDropFence &AssetDropFence() noexcept;

        /** @brief Borrows the drag-start Scene identity for a synchronous read. */
        [[nodiscard]] const AssetSceneDropFence &AssetDropFence() const noexcept;

        /** @brief Borrows the current physics edit fence for workspace publication. */
        [[nodiscard]] SceneTransactionContext &PhysicsContext() noexcept;

        /** @brief Borrows the displayed physics edit fence while preparing a request. */
        [[nodiscard]] const SceneTransactionContext &PhysicsContext() const noexcept;

        /** @brief Borrows the current prefab target for workspace selection updates. */
        [[nodiscard]] std::optional<PrefabHierarchyTarget> &PrefabSelection() noexcept;

        /** @brief Borrows the source-qualified prefab selection for this presentation. */
        [[nodiscard]] const std::optional<PrefabHierarchyTarget> &PrefabSelection() const noexcept;

        /** @brief Returns the focused document instance, or empty for panel focus. */
        [[nodiscard]] std::optional<DocumentInstanceId> ActiveDocument() const noexcept;

        /** @brief Borrows ordered document tabs until the next panel host mutation.
         * @details Include WorkspaceDocumentTab.h when consuming the span.
         */
        [[nodiscard]] std::span<const WorkspaceDocumentTab> DocumentTabs() const noexcept;

        /** @brief Borrows the current dock layout for read-only inspection. */
        [[nodiscard]] const WorkspaceLayout &Layout() const noexcept;

        /** @brief Supplies stable presentation storage when composing its sole panel host. */
        [[nodiscard]] WorkspacePanelPresentation &PanelPresentation() noexcept;

        /** @brief Borrows the dock projection for updates on the workspace lane. */
        [[nodiscard]] WorkspaceDockLayoutState &DockLayout() noexcept;

        /** @brief Borrows the dock projection used by the workspace presenter. */
        [[nodiscard]] const WorkspaceDockLayoutState &DockLayout() const noexcept;

        /** @brief Borrows World presentation storage for publication on the workspace lane. */
        [[nodiscard]] WorldWorkspacePresentation &World() noexcept;

        /** @brief Borrows the current World presentation for a synchronous read. */
        [[nodiscard]] const WorldWorkspacePresentation &World() const noexcept;

        /** @brief Borrows AI authoring storage for publication on the workspace lane. */
        [[nodiscard]] WorkspaceAiPresentation &Ai() noexcept;

        /** @brief Borrows the AI authoring projection for a synchronous read. */
        [[nodiscard]] const WorkspaceAiPresentation &Ai() const noexcept;

        /** @brief Borrows Terrain storage for publication on the workspace lane. */
        [[nodiscard]] TerrainWorkspacePresentation &Terrain() noexcept;

        /** @brief Borrows the Terrain projection for a synchronous read. */
        [[nodiscard]] const TerrainWorkspacePresentation &Terrain() const noexcept;

        /** @brief Reports whether an open World document is published to the workspace. */
        [[nodiscard]] bool HasWorldDocument() const noexcept;

        std::vector<NavigationDefinitionEditorTab> navigationDocuments;
        std::string projectRoot;
        std::string projectName;                   /**< Display name projected from canonical project metadata. */
        std::filesystem::path navigationScenePath; /**< Exact project-relative Scene namespace for saved navigation overlays. */
        Assets::AssetRegistryRevision assetRegistryRevision{};
        std::string contentBrowserOperationError;
        DocumentRevision documentRevision;
        std::uint64_t inspectorDocumentGeneration{};
        std::uint64_t inspectorBehaviorRegistryRevision{};
        std::uint64_t inspectorApprovalRevision{};
        std::uint64_t selectionRevision{};
        std::vector<InspectorProviderApproval> inspectorApprovals;
        std::vector<PhysicsProfileChoice> physicsProfiles;
        std::vector<PhysicsQueryChannelChoice> physicsQueryChannels;
        std::vector<PhysicsMaterialChoice> physicsMaterials;
        std::shared_ptr<const Physics::SurfaceCatalogSnapshot> characterSurfaces;
        std::vector<NavigationDefinitionSnapshot> navigationDefinitions;
        std::string navigationEditError;
        std::uint64_t physicsSelectionRevision{};
        std::string physicsEditError;
        std::vector<ColliderPresentation> viewportColliders;
        std::vector<ColliderEditTarget> selectedColliders;
        std::uint64_t colliderSelectionRevision{};
        std::vector<SceneObject> objects;
        std::shared_ptr<const PrefabHierarchyProjection> prefabHierarchy; /**< Owner-published bounded cache; no Draw I/O. */
        std::optional<Error> prefabHierarchyError;
        std::shared_ptr<const PrefabCreationOutcome> prefabCreationOutcome;
        std::optional<Error> prefabPostCommitError;
        bool prefabHierarchyUnavailable{}; /**< Preparation failed; retained rows are inspection-only, never a fresh publication. */
        std::shared_ptr<const ReplicationInspectorProjection>
            replicationInspector; /**< Detached schema evidence for the active registry. */
        std::vector<Gameplay::BehaviorDescriptor> availableBehaviors;
        std::uint64_t availableBehaviorsRevision{}; /**< Owner publication fence for menu/schema projections. */
        std::optional<SceneSource::SceneObjectId> hierarchyRevealObject;
        DocumentRevision hierarchyRevealRevision{};
        std::optional<SceneSource::SceneObjectId> primarySelection;
        std::vector<SceneSource::SceneObjectId> selectedObjects;
        EditorTransformTool activeTransformTool;

        EditorTransformSpace activeTransformSpace;
        EditorViewportCamera viewportCamera;
        bool hasViewportBackground{}; /**< Start with the grid hidden over an authored backdrop. */
        std::optional<Math::Mat4> primarySelectionWorldTransform;
        std::optional<Math::Mat4> primarySelectionPreviewWorldTransform;
        std::optional<Math::Mat4> primarySelectionParentWorldTransform;
        std::optional<Math::Aabb> primarySelectionWorldBounds;
        std::optional<Math::Aabb> primarySnapBounds;
        std::vector<std::pair<Math::Aabb, Math::Mat4>> snapTargets;
        std::vector<ViewportLightPresentation> viewportLights;
        bool isDirty = false;
        bool sceneExternalConflict = false;
        bool recoveryAvailable = false;
        std::shared_ptr<const PrefabApplyRecoveryCandidate> prefabApplyRecovery;
        PrefabApplyRecoveryNotice prefabApplyRecoveryNotice;
        bool canUndo = false;
        bool canRedo = false;
        EditorPlayState playState;
        EditorPlayViewSource playViewSource; /**< Actual host-selected private projection. */
        bool simulatorPreviewAvailable{};    /**< Actual current consumed simulator view; false forbids stale texture display. */
        std::string playError;
        float fps = 0.0F;

        std::vector<SequenceWorkspaceDocument> sequenceDocuments;
        std::vector<PCGWorkspaceDocument> pcgDocuments;
        std::shared_ptr<const PCGEditorCatalog> pcgCatalog;
        std::vector<UiCanvasWorkspaceDocument> uiCanvasDocuments;
        std::vector<PrefabDocumentSnapshot> prefabDocuments;
        std::optional<Error> prefabDocumentError;
        std::optional<Error> prefabOverrideError;
        bool prefabApplyAvailable{};
        bool prefabRecoveryAvailable{};
        std::shared_ptr<const DocumentRecoveryRecord> prefabRecovery;

    private:
        struct PresentationData;

        /** @brief Keeps independently copied or moved presentation storage engaged for the model's lifetime. */
        struct PresentationStorage final {
            PresentationStorage();
            ~PresentationStorage();
            PresentationStorage(const PresentationStorage &);
            PresentationStorage(PresentationStorage &&);
            PresentationStorage &operator=(const PresentationStorage &);
            PresentationStorage &operator=(PresentationStorage &&);

            std::unique_ptr<PresentationData> value;
        };

        PresentationStorage m_presentation;
    };

}  // namespace Horo::Editor
