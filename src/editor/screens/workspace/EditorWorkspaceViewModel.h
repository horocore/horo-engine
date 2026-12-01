#pragma once

#include "editor/gameplay/EditorPlayInspectionState.h"
#include "EditorPlayState.h"
#include "Horo/AI/DecisionIdentity.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Editor/AudioComponentPreview.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Editor/NavigationDefinitionDocument.h"
#include "Horo/Editor/WorldDocumentTypes.h"
#include "Horo/Editor/PhysicsInspector.h"
#include "Horo/Editor/SceneTransactionTypes.h"
#include "Horo/Editor/SequenceTimelineModel.h"
#include "Horo/Editor/SourceDocumentTypes.h"
#include "Horo/Editor/SourceEditingPlan.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "Horo/Foundation/OperationStore.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Gameplay/BehaviorTypes.h"
#include "Horo/Math/SceneMath.h"
#include "Horo/PCG/PCGNodeCatalog.h"
#include "Horo/Physics/PhysicsFilterIdentity.h"
#include "Horo/Runtime/Scene/EntityIdentity.h"
#include "Horo/Scene/SceneObjectId.h"
#include "editor/core/document/EditorDocumentRevision.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyTarget.h"
#include "editor/core/project_model/EditorViewportCamera.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/core/workspace/PhysicsInspectorChoices.h"
#include "editor/core/workspace/WorkspaceDockLayoutState.h"
#include "editor/project_model/EditorTransformTool.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocumentFence.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryChannelChoice.h"
#include "editor/screens/workspace/assets/AssetSceneDrop.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserProjection.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserTransfer.h"
#include "editor/screens/workspace/ai/RecentAiAsset.h"
#include "editor/screens/workspace/extensions/InspectorProviderApproval.h"
#include "editor/screens/workspace/panels/viewport/visualizers/light/ViewportLightPresentation.h"
#include "panels/viewport/ViewportSceneReview.h"
#include "editor/screens/workspace/pcg/PCGWorkspaceTypes.h"
#include "editor/screens/workspace/prefab/PrefabReviewState.h"
#include "editor/screens/workspace/prefab/document/PrefabDocumentPresentation.h"
#include "editor/screens/workspace/source/SourceCodeActionIntent.h"
#include "editor/screens/workspace/source/SourceLanguageStatus.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Horo::AI {
    class DecisionAssetValidationReport;
    class DecisionBlackboardProviderMetadata;
    class EnvironmentQueryAsset;
    struct QueryDebugSnapshot;
    struct DecisionGraphSource;
    class QuerySchemaRegistry;
}  // namespace Horo::AI

namespace Horo::Application {
    struct TerrainAuthoringCookCompletion;
    struct TerrainAuthoringAssetCreated;
    struct BlackboardUsageReview;
}  // namespace Horo::Application

namespace Horo::Editor::Language {
    struct LanguageResult;
    struct LanguageSourceFocus;
    struct ScriptModuleSourceBinding;
}  // namespace Horo::Editor::Language

namespace Horo::Editor {
    struct BlackboardWorkspaceDocument;
    struct DecisionGraphWorkspaceDocument;
    struct DecisionSchemaChoice;
    struct DecisionTaskChoice;
    struct DocumentRecoveryRecord;
    struct EditorPlayAgentInspection;
    struct EnvironmentQueryWorkspaceDocument;
    struct PrefabCreationOutcome;
    struct PrefabHierarchyProjection;
    struct SequenceDocument;
    struct SourceLanguageCodeActions;
    struct SourceLanguageCompletions;
    struct SourceLanguageReferences;
    struct SourceLanguageSymbols;
    class SourceReviewOverlay;
    struct SourceReviewApplication;
    struct UiCanvasWorkspaceDocument;
    struct WorldStreamingPreviewGeometry;

    namespace Proposals {
        struct SourceReviewAudit;
    }
    class TerrainDocumentHost;
    struct PrefabApplyRecoveryCandidate;

    struct TerrainToolCommand;
    struct TerrainToolSelection;
    /** @brief Workspace-owned source lease and separate transient presentation state. */
    struct SequenceWorkspaceDocument {
        std::shared_ptr<const SequenceDocument> source;
        SequenceTimelineState timeline;
    };

    /** @brief Requests the exact Blackboard target from a published Decision validation finding. */
    struct PlayDecisionGraphFocus final {
        DecisionGraphDocumentFence fence;
        AI::DecisionNodeId node;
        std::uint64_t request{};
    };

    struct NavigationDefinitionEditorState;

    struct NavigationDefinitionEditorTab final {
        DocumentIdentity identity;
        Assets::AssetId asset;
        std::shared_ptr<NavigationDefinitionEditorState> editor;
    };

    struct EditorWorkspaceViewModel {  // NOSONAR(cpp:S1820) Comprehensive workspace presentation model
        EditorWorkspaceViewModel();
        ~EditorWorkspaceViewModel();
        EditorWorkspaceViewModel(const EditorWorkspaceViewModel &);
        EditorWorkspaceViewModel(EditorWorkspaceViewModel &&);
        EditorWorkspaceViewModel &operator=(const EditorWorkspaceViewModel &);
        EditorWorkspaceViewModel &operator=(EditorWorkspaceViewModel &&);

        WorldViewportBinding worldViewport;
        std::shared_ptr<const WorldStreamingPreviewGeometry> worldStreamingPreview;
        std::optional<Error> worldStreamingPreviewError;
        std::optional<Error> worldStreamingMountError;
        std::string worldStreamingIndexPath;
        bool worldStreamingPreparing{};
        std::optional<Error> worldSourceError;
        std::optional<Error> worldLayerFailure; /**< Canonical layer failure; presentation resolves localized copy. */

        PartitionedWorldSnapshotLease worldDocument; /**< Immutable capture from the controller's canonical owner. */
        std::optional<WorldBrowserSnapshot> worldBrowser;
        WorldBrowserQuery worldBrowserQuery;
        std::optional<Error> worldDocumentError;
        std::string worldDocumentSource;
        bool worldBakeAvailable{};
        std::optional<OperationId> worldBakeOperation;
        bool worldBakeCurrent{}; /**< Exact published output matches current source and project capture. */
        bool audioPreviewAvailable{};
        std::optional<AudioComponentPreviewSnapshot> audioPreview;
        std::optional<Error> audioPreviewFailure;
        std::vector<NavigationDefinitionEditorTab> navigationDocuments;
        std::string projectRoot;
        std::string projectName;                   /**< Display name projected from canonical project metadata. */
        std::filesystem::path navigationScenePath; /**< Exact project-relative Scene namespace for saved navigation overlays. */
        Assets::AssetRegistryRevision assetRegistryRevision{};
        ContentBrowserDirectory contentBrowser;
        std::vector<RecentAiAsset> recentAiAssets;
        std::string contentBrowserOperationError;
        ContentBrowserClipboardState contentBrowserClipboard;
        bool contentBrowserCanNavigateBack{false};
        bool contentBrowserCanNavigateForward{false};
        DocumentRevision documentRevision;
        AssetSceneDropFence assetDropFence;
        std::uint64_t inspectorDocumentGeneration{};
        std::uint64_t inspectorBehaviorRegistryRevision{};
        std::uint64_t inspectorApprovalRevision{};
        std::uint64_t selectionRevision{};
        std::vector<InspectorProviderApproval> inspectorApprovals;
        SceneTransactionContext physicsContext;
        std::vector<PhysicsProfileChoice> physicsProfiles;
        std::vector<PhysicsQueryChannelChoice> physicsQueryChannels;
        std::vector<PhysicsMaterialChoice> physicsMaterials;
        std::vector<NavigationDefinitionSnapshot> navigationDefinitions;
        std::string navigationEditError;
        std::uint64_t physicsSelectionRevision{};
        std::string physicsEditError;
        std::vector<ColliderPresentation> viewportColliders;
        std::vector<ColliderEditTarget> selectedColliders;
        std::uint64_t colliderSelectionRevision{};
        std::vector<SceneObject> objects;
        std::shared_ptr<const PrefabHierarchyProjection> prefabHierarchy; /**< Owner-published bounded cache; no Draw I/O. */
        std::optional<PrefabHierarchyTarget> prefabSelection;
        std::optional<Error> prefabHierarchyError;
        std::shared_ptr<const PrefabCreationOutcome> prefabCreationOutcome;
        std::optional<Error> prefabPostCommitError;
        bool prefabHierarchyUnavailable{}; /**< Preparation failed; retained rows are inspection-only, never a fresh publication. */
        std::vector<Gameplay::BehaviorDescriptor> availableBehaviors;
        std::uint64_t availableBehaviorsRevision{}; /**< Owner publication fence for menu/schema projections. */
        std::optional<SceneSource::SceneObjectId> hierarchyRevealObject;
        DocumentRevision hierarchyRevealRevision{};
        std::optional<SceneSource::SceneObjectId> primarySelection;
        std::vector<SceneSource::SceneObjectId> selectedObjects;
        EditorTransformTool activeTransformTool{EditorTransformTool::Select};

        using AgentSceneReviewView = Horo::Editor::AgentSceneReviewView;
        std::optional<AgentSceneReviewView> agentSceneReview;
        EditorTransformSpace activeTransformSpace{EditorTransformSpace::Local};
        EditorViewportCamera viewportCamera;
        std::optional<Math::Mat4> primarySelectionWorldTransform;
        std::optional<Math::Mat4> primarySelectionPreviewWorldTransform;
        std::optional<Math::Mat4> primarySelectionParentWorldTransform;
        std::optional<Math::Aabb> primarySelectionWorldBounds;
        std::vector<ViewportLightPresentation> viewportLights;
        bool isDirty = false;
        bool sceneExternalConflict = false;
        bool recoveryAvailable = false;
        std::shared_ptr<const PrefabApplyRecoveryCandidate> prefabApplyRecovery;
        PrefabApplyRecoveryNotice prefabApplyRecoveryNotice{};
        bool canUndo = false;
        bool canRedo = false;
        EditorPlayState playState{EditorPlayState::Idle};
        EditorPlayViewSource playViewSource{EditorPlayViewSource::AuthoredCamera}; /**< Actual host-selected private projection. */
        bool simulatorPreviewAvailable{}; /**< Actual current consumed simulator view; false forbids stale texture display. */
        std::string playError;
        std::optional<EditorPlayDecisionProblem> playDecisionProblem;
        std::optional<PlayDecisionGraphFocus> playDecisionGraphFocus;
        bool playDecisionGraphUnavailable{};
        std::vector<EditorPlayAgentInspection> playAgentInspection;
        DocumentInstanceId playQueryDocument;
        EditorPlayQueryInspection playQueryInspection;
        std::optional<EditorPlayDecisionDebugState> playDecisionDebug;
        bool playDecisionObjectAvailable{};
        float fps = 0.0F;

        std::vector<SequenceWorkspaceDocument> sequenceDocuments;
        std::vector<EnvironmentQueryWorkspaceDocument> environmentQueryDocuments;
        bool environmentQueryCreationAvailable{};
        std::vector<BlackboardWorkspaceDocument> blackboardDocuments;
        bool blackboardCreationAvailable{};
        std::vector<DecisionSchemaChoice> decisionSchemaChoices;
        std::vector<DecisionSchemaChoice> behaviorTreeSubtreeChoices;
        std::vector<DecisionSchemaChoice> behaviorTreeQueryChoices;
        std::vector<DecisionTaskChoice> decisionTaskChoices;
        std::vector<DecisionTaskChoice> decisionTaskPaletteChoices; /**< All observed contracts, including unavailable authoring roles. */
        std::vector<DecisionTaskChoice> behaviorTreeTaskChoices;
        std::shared_ptr<const AI::DecisionBlackboardProviderMetadata> decisionProviderMetadata; /**< Detached current Project catalog. */
        bool decisionPackageActivationTrustRequired{}; /**< Current package activation failure from the exact Project package owner. */
        std::vector<DecisionGraphWorkspaceDocument> decisionGraphDocuments;
        std::vector<PCGWorkspaceDocument> pcgDocuments;
        std::vector<PCGPaletteEntry> pcgPalette;
        PCG::PCGNodeCatalogSnapshot pcgSchemas;
        std::vector<SourceDocumentSnapshot> sourceDocuments;
        SourceDocumentSnapshot appliedReviewSource; /**< Exact active buffer from the latest live source review receipt. */
        std::map<DocumentInstanceId, std::shared_ptr<const Language::LanguageResult>> sourceLanguageDiagnostics;
        std::shared_ptr<const Language::LanguageSourceFocus> sourceLanguageFocus;
        std::shared_ptr<const SourceLanguageCompletions> sourceCompletions;
        std::shared_ptr<const SourceLanguageReferences> sourceReferences;
        std::shared_ptr<const SourceLanguageSymbols> sourceSymbols;
        std::shared_ptr<const SourceLanguageCodeActions> sourceCodeActions;
        std::optional<SourceCodeActionIntent> sourceCodeActionPreview;
        std::vector<Language::ScriptModuleSourceBinding> sourceScriptBindings;
        std::optional<SourceLanguageHover> sourceLanguageHover;
        std::optional<SourceLanguageStatus> sourceLanguageStatus;
        bool sourceLanguageConfigured{};
        bool sourceLanguageUnavailable{}; /**< Native source editing remains available. */
        std::vector<UiCanvasWorkspaceDocument> uiCanvasDocuments;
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
        std::vector<PrefabDocumentSnapshot> prefabDocuments;
        std::optional<Error> prefabDocumentError;
        std::optional<Error> prefabOverrideError;
        bool prefabApplyAvailable{};
        bool prefabRecoveryAvailable{};
        std::shared_ptr<const DocumentRecoveryRecord> prefabRecovery;
        std::vector<SourceHistoryState> sourceHistory;
        std::optional<Result<SourceEditingPublication>> sourceEditingResult;

        WorkspaceDockLayoutState dockLayout;
        WorkspacePanelHost workspacePanelHost;
    };

}  // namespace Horo::Editor
