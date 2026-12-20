#pragma once

/** @file EditorWorkspaceViewCommandData.h @brief Typed requests emitted by Editor workspace surfaces. */

#include "Horo/AI/AIIdentity.h"
#include "Horo/Assets/AssetRegistryRevision.h"
#include "Horo/Editor/ActivityBarSlot.h"
#include "Horo/Editor/AudioComponentPreviewOutputSwitch.h"
#include "Horo/Editor/EditorMenuModel.h"
#include "Horo/Editor/EditorWorkspaceEvents.h"
#include "Horo/Editor/SequenceTimelineState.h"
#include "Horo/Editor/SourceEditingCommand.h"
#include "Horo/Editor/SourceFileOpenRequest.h"
#include "Horo/Editor/SourceSaveRequest.h"
#include "Horo/Editor/WorkspacePanelDropKind.h"
#include "Horo/Editor/WorldBrowserQuery.h"
#include "Horo/Editor/WorldDocumentFence.h"
#include "Horo/Foundation/OperationId.h"
#include "Horo/Gameplay/BehaviorInstanceId.h"
#include "Horo/Gameplay/BehaviorTypeId.h"
#include "Horo/Runtime/Scene/CameraProjection.h"
#include "Horo/Runtime/Scene/EntityIdentity.h"
#include "Horo/Runtime/Scene/LightComponent.h"
#include "Horo/Runtime/Scene/PrimitiveId.h"
#include "editor/core/document/EditorDocumentRevision.h"
#include "editor/core/document/SceneComponentType.h"
#include "editor/core/document/SceneObjectEditorState.h"
#include "editor/core/document/SceneObjectTransformUpdate.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyCommand.h"
#include "editor/core/project_model/EditorSceneObjectId.h"
#include "editor/core/workspace/EditorViewportNavigationTypes.h"
#include "editor/core/workspace/PhysicsInspectorCommand.h"
#include "editor/core/workspace/WorkspaceDockPlacement.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocumentFence.h"
#include "editor/screens/workspace/ai/decisions/DecisionWorkspaceNavigation.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryPreviewRequest.h"
#include "editor/screens/workspace/assets/AssetSceneDropRequest.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserTransfer.h"
#include "editor/screens/workspace/commands/WorkspaceAiAuthoringCommand.h"
#include "editor/screens/workspace/docking/BuildDiagnosticNavigation.h"
#include "editor/screens/workspace/gameplay/GameplayBehaviorRequest.h"
#include "editor/screens/workspace/panels/input_mapping/GyroscopeBindingEditRequest.h"
#include "editor/screens/workspace/pcg/PCGEditorRequest.h"
#include "editor/screens/workspace/prefab/assets/PrefabCreationIntent.h"
#include "editor/source_editor/SourceReviewCommand.h"
#include "panels/viewport/ViewportSceneReviewDecision.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Gameplay {
    struct BehaviorComponent;
}

namespace Horo::Runtime {
    struct AudioListenerComponent;
    struct AudioSourceComponent;
    struct CameraComponent;
    struct CharacterControllerComponent;
    struct TriggerVolumeComponent;
}  // namespace Horo::Runtime

namespace Horo::Editor {
    enum class EditorTransformSpace;
    enum class EditorTransformTool;
    enum class EditorViewportAxisView : std::uint8_t;

    class SourceReviewOverlay;
    struct ColliderViewportRequest;
    struct DocumentRecoveryRecord;
    struct EditorPlayDecisionDebugCommand;
    struct EditorPlayDecisionReloadRequest;
    struct InspectorExtensionEdit;
    struct PrefabApplyRecoveryCandidate;
    struct PrefabWorkspaceDocumentRequest;
    struct SourceLanguageAction;
    struct TerrainToolCommand;
    struct WorldLayerIntent;
    struct WorldSourceToolCommand;

    namespace Proposals {
        struct SourceReviewAudit;
    }

    enum class EditorWorkspaceViewCommand {
        None,
        WorldSourceTool,
        WorldLayerAuthoring,
        OpenCreateWorldLayer,

        MountWorldStreamingPreview,
        UnmountWorldStreamingPreview,
        OpenWorldCompositionSource,
        QueryWorldComposition,
        CloseWorldComposition,
        BakeWorldCells,
        ValidateWorldCells,
        CancelWorldBake,
        PrefabDocument,
        FocusWorkspaceDocument,
        CloseWorkspaceDocument,
        MoveWorkspaceDocument,
        FocusSequenceDocument,
        CloseSequenceDocument,
        UpdateSequenceTimeline,
        EditPCGGraph,
        ReturnToWelcome,
        SourceDocumentInteraction,
        SourceLanguage,
        ReviewSourceProposal,
        SaveSourceDocument,
        SaveSourceDocumentAs,
        SaveAllSourceDocuments,
        CloseSourceDocument,
        UiCanvas,
        SaveScene,
        SaveSceneAs,
        SaveSceneCopyAs,
        CompareExternalScene,
        ReloadExternalScene,
        OverwriteExternalScene,
        RestoreSceneRecovery,
        ReviewPrefabApplyRecovery,
        RestorePrefabApplyRecovery,
        DiscardSceneRecovery,
        UndoScene,
        RedoScene,
        StartPlay,
        NavigatePlayDecisionProblem,
        NavigatePlayDecisionGraphProblem,
        ControlPlayDecision,
        ReloadPlayDecision,
        PausePlay,
        ResumePlay,
        StepPlay,
        StopPlay,
        CreatePrimitive,
        PreviewAssetPlacement,
        CancelAssetPlacementPreview,
        InstantiateAsset,
        DuplicateObject,
        DeleteObject,
        DeleteSelectedObjects,
        SelectObject,
        PrefabHierarchy,
        CreatePrefabFromSelection,
        PickViewport,
        NavigateViewport,
        AlignViewportToAxis,
        ChangeViewportProjection,
        FocusViewportSelection,
        ChangeTransformTool,
        ChangeTransformSpace,
        PreviewObjectTransform,
        CommitObjectTransform,
        CancelObjectTransformPreview,
        ResolveAgentSceneReview,
        PreviewLightComponent,
        CancelLightComponentPreview,
        UpdateObjectName,
        UpdateCameraComponent,
        UpdateLightComponent,
        UpdateTriggerVolumeComponent,
        UpdatePhysicsComponents,
        UpdateNavigationComponents,
        SelectPhysicsColliders,
        CommitPhysicsColliders,
        UpdateAudioSourceComponent,
        UpdateCharacterComponent,
        StartAudioComponentPreview,
        StopAudioComponentPreview,
        UpdateAudioListenerComponent,
        UpdateObjectEditorState,
        AddComponentToObject,
        RemoveComponentFromObject,
        AttachBehaviorToObject,
        UpdateBehaviorOnObject,
        UpdateInspectorBehaviorField,
        ApproveInspectorContribution,
        RemoveBehaviorFromObject,
        NavigateContentBrowser,
        NavigateContentBrowserBack,
        NavigateContentBrowserForward,
        NavigateContentBrowserUp,
        RefreshContentBrowser,
        RenameContentBrowserEntry,
        DeleteContentBrowserEntry,
        DuplicateContentBrowserAsset,
        CopyContentBrowserAsset,
        CutContentBrowserAsset,
        PasteContentBrowserAsset,
        TransferContentBrowserAsset,
        CancelContentBrowserClipboard,
        CreateContentBrowserFolder,
        CreateSequenceAsset,
        CreateEnvironmentQuery,
        CreateBlackboardSchema,
        CreateStateMachine,
        CreateTaskDecision,
        ReviewInitialTreeQuery,
        CreateLuaBehavior,
        CreateNativeBehavior,
        ReimportContentBrowserAsset,
        RevealContentBrowserEntry,
        OpenSourceFile,
        OpenRecentAiAsset,
        PreviewEnvironmentQuery,
        EditEnvironmentQuery,
        EditDecisionStateMachine,
        EditDecisionBehaviorTree,
        EditDecisionUtilityGraph,
        EditDecisionLayout,
        ResolveDecisionExternalChange,
        OpenDecisionDiagnosticFinding,
        ReloadExternalDecisionGraph,
        MergeExternalDecisionGraph,
        KeepLocalDecisionGraph,
        RestoreDecisionGraphRecovery,
        DiscardDecisionGraphRecovery,
        OpenDiagnosticSource,
        ChangeActivePanel,
        CloseWorkspacePanel,
        ReorderActivityBarItem,
        DockWorkspacePanel,
        ResizePanel,
        OpenPlayTopologyProfiles,
        TerrainTool,
        CreateTerrainLayerSet,
        CreateTerrainFoliageType,
        OpenGyroscopeBinding,
        BlackboardDocument,
        ApplySourceReview,
        UndoSourceReview,
        BuildSourceReview,
        TestSourceReview,
        NavigatePlayDecisionDiagnostic,
        BindXrSimulator,
        ReleaseXrSimulator,
        ReparentObject,
    };

    /** @brief Hierarchy drop bound to the scene revision where the drag began. */
    struct HierarchyObjectDrop {
        SceneObjectId object;
        std::optional<SceneObjectId> parent;
        DocumentRevision revision;
    };

    struct WorkspacePanelDropTarget {
        std::string targetNodeId;
        WorkspacePanelDropKind kind = WorkspacePanelDropKind::TabCenter;
    };

    /** @brief Complete stable object-selection replacement requested by a UI adapter. */
    struct ObjectSelectionRequest {
        std::vector<SceneObjectId> objects;
        std::optional<SceneObjectId> primary;
    };

    struct EditorWorkspaceViewCommandData {  // NOSONAR(cpp:S1820) Command payload variant container
        EditorWorkspaceViewCommand command = EditorWorkspaceViewCommand::None;
        std::optional<GyroscopeBindingEditRequest> gyroscopeBinding;
        std::optional<WorldBrowserQuery> worldBrowserQuery;
        std::optional<WorldDocumentFence> worldDocumentFence;
        std::optional<OperationId> worldBakeOperation; /**< Exact accepted operation targeted by a cancellation intent. */
        std::shared_ptr<const WorldSourceToolCommand> worldSource;
        std::shared_ptr<const TerrainToolCommand> terrainTool;
        std::shared_ptr<const WorldLayerIntent> worldLayerIntent;
        std::optional<DocumentInstanceId> documentInstance;
        std::optional<PlayDecisionNavigationRequest> playDecisionNavigation;
        std::optional<PlayDecisionGraphNavigationRequest> playDecisionGraphNavigation;
        std::optional<AI::AgentHandle> visiblePlayDecisionInspector;
        std::shared_ptr<const EditorPlayDecisionDebugCommand> playDecisionDebugCommand;
        std::shared_ptr<const EditorPlayDecisionReloadRequest> playDecisionReload;
        std::optional<DocumentInstanceId> documentMoveBefore;
        std::shared_ptr<const PrefabWorkspaceDocumentRequest> prefabDocument;
        std::shared_ptr<const PrefabApplyRecoveryCandidate> prefabApplyRecovery;
        std::optional<SourceEditingCommand> sourceInteraction;
        std::shared_ptr<const SourceLanguageAction> sourceLanguage;
        std::shared_ptr<const SourceReviewOverlay> sourceReview;
        bool sourceTextInputOwned{}; /**< Current-frame ownership, independent of whether text changed. */
        std::optional<SourceSaveRequest> sourceSave;
        SourceCloseDecision sourceCloseDecision{SourceCloseDecision::Cancel};
        WorkspaceAiAuthoringCommand ai;
        std::optional<SequenceTimelineState> sequenceTimeline;
        std::optional<PCGEditorRequest> pcgRequest;
        std::optional<EditorMenuInvocation> menuInvocation = std::nullopt;
        std::optional<ObjectSelectionRequest> objectSelection = std::nullopt;
        std::optional<PrefabHierarchyCommand> prefabHierarchy;
        std::optional<PrefabCreationIntent> prefabCreation;
        std::optional<int> targetIndex = std::nullopt;
        std::optional<HierarchyObjectDrop> hierarchyDrop;
        std::optional<SceneObjectId> objectPayload = std::nullopt;
        std::optional<Runtime::PrimitiveId> primitivePayload = std::nullopt;
        std::optional<Math::Transform> transformPayload = std::nullopt;
        std::optional<std::vector<SceneObjectTransformUpdate>> transformUpdates = std::nullopt;

        using AgentSceneReviewDecision = Horo::Editor::AgentSceneReviewDecision;
        std::optional<AgentSceneReviewDecision> agentSceneReviewDecision;
        std::optional<ViewportPickRequest> viewportPickPayload = std::nullopt;
        std::optional<EditorViewportNavigationDelta> viewportNavigationPayload = std::nullopt;
        std::optional<EditorViewportAxisView> viewportAxisPayload = std::nullopt;
        std::optional<Runtime::CameraProjection> viewportProjectionPayload = std::nullopt;
        std::shared_ptr<const Runtime::CameraComponent> cameraPayload;
        std::optional<Runtime::LightComponent> lightPayload = std::nullopt;
        std::shared_ptr<const Runtime::TriggerVolumeComponent> triggerVolumePayload;
        PhysicsInspectorCommand physicsPayload;
        std::shared_ptr<const ColliderViewportRequest> colliderPayload;
        std::shared_ptr<const Runtime::AudioSourceComponent> audioSourcePayload;
        std::shared_ptr<const Runtime::CharacterControllerComponent> characterPayload;
        std::shared_ptr<const Runtime::AudioListenerComponent> audioListenerPayload;
        std::optional<DocumentRevision> audioPreviewRevision;
        std::optional<AudioComponentPreviewOutputSwitch> audioPreviewOutputSwitch;
        std::optional<SceneObjectEditorState> editorStatePayload = std::nullopt;
        std::optional<ComponentType> componentTypePayload = std::nullopt;
        std::optional<Gameplay::BehaviorTypeId> behaviorTypePayload = std::nullopt;
        std::shared_ptr<const Gameplay::BehaviorComponent> behaviorPayload;
        std::shared_ptr<const InspectorExtensionEdit> inspectorEdit;
        std::optional<Gameplay::BehaviorInstanceId> behaviorInstancePayload = std::nullopt;
        std::optional<EditorTransformTool> transformToolPayload = std::nullopt;
        std::optional<EditorTransformSpace> transformSpacePayload = std::nullopt;
        std::optional<std::string> stringPayload = std::nullopt;
        std::optional<std::string> secondaryStringPayload = std::nullopt;
        std::optional<float> floatPayload = std::nullopt;
        std::optional<WorkspaceLayoutSize> layoutPayload = std::nullopt;
        std::optional<ActivityBarSlot> activityBarSlot = std::nullopt;
        std::optional<BottomDockSlot> bottomDockSlot = std::nullopt;
        std::optional<SideDockSlot> sideDockSlot = std::nullopt;
        std::optional<WorkspacePanelDropTarget> workspaceDropTarget = std::nullopt;
        std::optional<ContentBrowserAssetTransferRequest> contentBrowserTransfer = std::nullopt;
        std::optional<SourceOpenRequest> sourceOpenRequest = std::nullopt;
        std::optional<Assets::AssetId> recentAiAsset = std::nullopt;
        std::optional<EnvironmentQueryPreviewRequest> environmentQueryPreview;
        std::optional<DecisionDiagnosticFindingRequest> decisionDiagnosticFinding;
        std::optional<DecisionGraphDocumentFence> decisionGraphFence;
        std::shared_ptr<const DocumentRecoveryRecord> decisionGraphRecovery;
        std::optional<DiagnosticSourceRequest> diagnosticSource = std::nullopt;
        std::optional<CreateGameplayBehaviorRequest> gameplayBehaviorRequest = std::nullopt;
        std::optional<AssetSceneDropRequest> assetSceneDrop = std::nullopt;
        SourceReviewCommand sourceReviewCommand;
        CancellationToken sourceReviewLifetime;
        std::shared_ptr<const Proposals::SourceReviewAudit> sourceReviewValidationAudit;
        std::uint64_t playDecisionDiagnosticSequence{};
    };
}  // namespace Horo::Editor
