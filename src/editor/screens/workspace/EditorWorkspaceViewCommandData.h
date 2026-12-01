#pragma once

/** @file EditorWorkspaceViewCommandData.h @brief Typed requests emitted by Editor workspace surfaces. */

#include "EditorPlayInspection.h"
#include "Horo/AI/EnvironmentQueryAuthoring.h"
#include "Horo/Editor/ActivityBarLayout.h"
#include "Horo/Editor/AudioComponentPreview.h"
#include "Horo/Editor/BlackboardSchemaDocument.h"
#include "Horo/Editor/EditorMenuModel.h"
#include "Horo/Editor/EditorWorkspaceEvents.h"
#include "Horo/Editor/PartitionedWorldWorkspace.h"
#include "Horo/Editor/SequenceDocument.h"
#include "Horo/Editor/SourceEditingPlan.h"
#include "Horo/Editor/SourceFileOpenRequest.h"
#include "Horo/Editor/SourceLanguageRequest.h"
#include "Horo/Editor/UiCanvasDocument.h"
#include "Horo/Editor/UiInspectorResources.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "editor/core/document/EditorDocumentRevision.h"
#include "editor/core/document/SceneComponentType.h"
#include "editor/core/document/SceneObjectEditorState.h"
#include "editor/core/document/SceneObjectTransformUpdate.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyCommand.h"
#include "editor/core/project_model/SceneObjectPreview.h"
#include "editor/core/workspace/NavigationInspectorRequest.h"
#include "editor/core/workspace/PhysicsInspectorRequest.h"
#include "editor/document/WorldLayerIntent.h"
#include "editor/project_model/EditorTransformTool.h"
#include "editor/project_model/EditorViewportModel.h"
#include "editor/screens/workspace/ai/AiAssetCreationRequests.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocument.h"
#include "editor/screens/workspace/ai/decisions/graph/DecisionGraphLayoutTypes.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionStateMachineAuthoring.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryDocumentFence.h"
#include "editor/screens/workspace/assets/AssetSceneDrop.h"
#include "editor/screens/workspace/docking/BuildDiagnosticNavigation.h"
#include "editor/screens/workspace/extensions/InspectorExtensionEdit.h"
#include "editor/screens/workspace/gameplay/GameplayBehaviorRequest.h"
#include "editor/screens/workspace/panels/input_mapping/GyroscopeBindingEditRequest.h"
#include "editor/screens/workspace/pcg/PCGWorkspaceTypes.h"
#include "editor/screens/workspace/prefab/assets/PrefabCreationIntent.h"
#include "editor/screens/workspace/prefab/document/PrefabDocumentPresentation.h"
#include "editor/screens/workspace/source/SourceCodeActionIntent.h"
#include "editor/ui/UiCanvasPreview.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace Horo::Application {
    struct BlackboardUsageReview;
}

namespace Horo::Editor {
    class SourceReviewOverlay;
    struct SourceReviewApplication;
    struct PrefabApplyRecoveryCandidate;
    struct TerrainToolCommand;
    struct SourceLanguageCompletions;
    struct SourceLanguageReferences;
    struct SourceLanguageSymbols;

    namespace Proposals {
        struct SourceReviewAudit;
    }

    /** @brief Typed viewport intent, executed only by the controller against its composed world owner. */
    enum class WorldSourceToolAction : std::uint8_t {
        Create,
        Edit,
        Remove,
        Undo,
        Redo
    };

    struct WorldSourceToolCommand {
        WorldSourceToolAction action{};
        WorldSourceEdit edit;
        Math::WorldCoordinate64 globalOrigin;
        std::uint64_t viewRevision{};
    };

    /** @brief Closed prefab application intents; destructive decisions are explicit. */
    enum class PrefabDocumentAction {
        Save,
        Undo,
        Redo,
        Reload,
        DiscardAndReload,
        Recover,
        DiscardRecovery,
        DiscardAndClose,
        CompareExternal,
        KeepExternalDraft,
        SaveAs
    };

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
        RequestSourceLanguage,
        ApplySourceCompletion,
        OpenSourceReference,
        SelectSourceSymbol,
        ReviewSourceCodeAction,
        ReviewSourceProposal,
        SaveSourceDocument,
        SaveSourceDocumentAs,
        SaveAllSourceDocuments,
        CloseSourceDocument,
        UiCanvasSelect,
        UiCanvasCreate,
        UiCanvasMove,
        UiCanvasSearch,
        UiCanvasUndo,
        UiCanvasRedo,
        UiCanvasSave,
        UiCanvasApplyPresentation,
        UiCanvasSelectTheme,
        UiCanvasUpdatePreview,
        UiCanvasCommitLayout,
        UiCanvasReload,
        UiCanvasRecover,
        UiCanvasDiscardRecovery,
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
        CreateEnvironmentQuery,
        CreateBlackboardSchema,
        CreateStateMachine,
        CreateTaskDecision,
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
        OpenDecisionDiagnosticKey,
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
    };

    enum class BottomDockSlot {
        Left,
        Right,
    };

    enum class SideDockSlot {
        Top,
        Bottom,
    };

    struct WorkspacePanelDropTarget {
        std::string targetNodeId;
        WorkspacePanelHost::DropKind kind = WorkspacePanelHost::DropKind::TabCenter;
    };

    /** @brief Complete stable object-selection replacement requested by a UI adapter. */
    struct ObjectSelectionRequest {
        std::vector<SceneObjectId> objects;
        std::optional<SceneObjectId> primary;
    };

    /** @brief Operation selected for a direct Content Browser asset transfer. */
    enum class ContentBrowserTransferMode : std::uint8_t {
        Copy,
        Move,
    };

    /** @brief Absolute source and destination carried by a Content Browser drag/drop request. */
    struct ContentBrowserAssetTransferRequest {
        std::string absoluteSourcePath;
        std::string absoluteDestinationDirectory;
        ContentBrowserTransferMode mode{ContentBrowserTransferMode::Move};
    };

    /** @brief UI request carrying the exact source presented when the user chose an action. */
    struct SourceLanguageIntent final {
        SourceDocumentSnapshot source;
        SourceLanguageRequestKind kind{};
        SourceEditingView view;
    };

    /** @brief Explicit acceptance of one item from the current presentation. */
    struct SourceCompletionIntent final {
        std::shared_ptr<const SourceLanguageCompletions> result;
        std::size_t index{};
    };

    /** @brief User selection from the currently presented reference results. */
    struct SourceReferenceIntent final {
        std::shared_ptr<const SourceLanguageReferences> result;
        std::size_t index{};
    };

    /** @brief Selection from the published source symbol list. */
    struct SourceSymbolIntent final {
        std::shared_ptr<const SourceLanguageSymbols> result;
        std::size_t index{};
    };

    /** @brief Confirmed creation with an explicit directory and typed native query options. */
    struct EnvironmentQueryCreationRequest final {
        std::string directory;
        std::string name;
        AI::QueryPointLattice lattice;
        std::uint32_t maximumResults{};
        std::optional<AI::QueryPointDistanceTest> distance;
        std::optional<AI::QueryPerceptionMatch> perception; /**< Present for an Actor Perception query. */
        AI::AlternatePointGenerator alternateGenerator;
    };

    /** @brief One workspace-only preview action. */
    enum class EnvironmentQueryPreviewAction : std::uint8_t {
        Run,
        Cancel,
        FocusCandidate
    };

    /** @brief A request correlated to the exact saved query and current authored Scene. */
    struct EnvironmentQueryPreviewRequest final {
        DocumentInstanceId instance;
        Sha256Digest source;
        DocumentRevision scene;
        std::optional<SceneObjectId> anchor;
        EnvironmentQueryPreviewAction action{EnvironmentQueryPreviewAction::Run};
        std::optional<SceneObjectId> target;
        std::shared_ptr<const AI::QueryDebugSnapshot> previewEvidence; /**< Exact presented publication for candidate navigation. */
        std::optional<std::uint32_t> candidate;
    };

    /** @brief Ordinary semantic edit and history actions from the saved Query tab. */
    enum class EnvironmentQueryEditAction : std::uint8_t {
        Apply,
        Undo,
        Redo,
        Save,
        ReloadExternal,
        MergeExternal,
        KeepLocal,
        RestoreRecovery,
        DiscardRecovery
    };

    struct EnvironmentQueryVisibilityStageAddition final {
        std::array<std::uint8_t, 16> channel;
    };

    struct EnvironmentQueryNavigationStageAddition final {
        std::optional<double> maximumScoredCost;
        std::uint32_t scoreWeight{1};
    };

    /** @brief Native point-test edit, keyed by exact descriptor and optional existing stage identity. */
    struct EnvironmentQueryGameplayStageEdit final {
        AI::QueryTestId test;
        AI::QueryStageId stage;                                        /**< Empty when appending a test. */
        std::optional<std::vector<AI::QueryPropertyValue>> properties; /**< Empty optional removes a stage. */
    };

    /** @brief An optional structural edit: append a typed test or remove one exact stage. */
    using EnvironmentQueryStageChange =
        std::variant<std::monostate, AI::QueryPointDistanceTest, EnvironmentQueryVisibilityStageAddition,
                     EnvironmentQueryNavigationStageAddition, AI::QueryStageId, EnvironmentQueryGameplayStageEdit>;

    /** @brief A typed transaction correlated to exactly one authoring revision. */
    struct EnvironmentQueryEditRequest final {
        EnvironmentQueryDocumentFence fence;
        EnvironmentQueryEditAction action{EnvironmentQueryEditAction::Apply};
        std::optional<AI::BuiltinPointQuerySettings> settings;
        EnvironmentQueryStageChange stageChange;
        std::shared_ptr<const DocumentRecoveryRecord> recovery;
        std::optional<AI::BuiltinPerceptionQuerySettings> perception;
    };

    /** @brief Explicit choices for the reviewed Decision source pair. */
    enum class DecisionExternalAction : std::uint8_t {
        Review,
        Reload,
        Merge,
        KeepDraft,
        AcceptDiskPair
    };

    namespace DecisionExternalErrors {
        extern HORO_ERROR_DESCRIPTOR_IMPORT const ErrorCodeDescriptor Overlap;
    }

    struct DecisionExternalRequest final {
        DecisionGraphDocumentFence fence;
        DecisionExternalAction action{DecisionExternalAction::Review};
        std::optional<DecisionExternalReview> reviewed;
    };

    /** @brief Commands emitted by Blackboard presentation for an exact document revision. */
    enum class BlackboardDocumentOperation : std::uint8_t {
        Edit,
        Undo,
        Redo,
        Save,
        Reload,
        ReloadDiscardingDraft,
        MergeExternal,
        KeepLocal,
        RestoreRecovery,
        DiscardRecovery,
        ReviewUsages,
        ApplyReviewedEdit
    };

    struct BlackboardWorkspaceRequest final {
        BlackboardDocumentFence fence;
        BlackboardDocumentOperation operation{BlackboardDocumentOperation::Edit};
        std::optional<BlackboardSchemaEdit> edit;
        std::optional<AI::BlackboardKeyId> reviewKey;
        std::optional<AI::BlackboardKeyId> replacement;
        std::shared_ptr<const Application::BlackboardUsageReview> expectedReview;
        std::shared_ptr<const DocumentRecoveryRecord> recovery;
    };

    struct DecisionDiagnosticKeyRequest final {
        DecisionGraphDocumentFence fence;
        AI::BlackboardSchemaId schema;
        AI::BlackboardKeyId key;
    };

    /** @brief Exact typed entity navigation issued for the on-screen Decision problem. */
    struct PlayDecisionNavigationRequest final {
        std::uint64_t tick{};
        AI::AgentId agent;
        Runtime::EntityRef entity;
    };

    /** @brief Exact runtime report and semantic source target selected from the Game panel. */
    struct PlayDecisionGraphNavigationRequest final {
        Runtime::SceneRuntimeId scene;
        std::uint64_t tick{};
        AI::AgentId agent;
        AI::DecisionGraphAssetId graph;
        AI::DecisionNodeId node;
    };

    struct EditorWorkspaceViewCommandData {  // NOSONAR(cpp:S1820) Command payload variant container
        EditorWorkspaceViewCommand command = EditorWorkspaceViewCommand::None;
        std::optional<GyroscopeBindingEditRequest> gyroscopeBinding;
        std::optional<WorldBrowserQuery> worldBrowserQuery;
        std::optional<WorldDocumentFence> worldDocumentFence;
        std::optional<OperationId> worldBakeOperation; /**< Exact accepted operation targeted by a cancellation intent. */
        std::optional<WorldSourceToolCommand> worldSource;
        std::shared_ptr<const TerrainToolCommand> terrainTool;
        std::optional<WorldLayerIntent> worldLayerIntent;
        std::optional<DocumentInstanceId> documentInstance;
        std::optional<PlayDecisionNavigationRequest> playDecisionNavigation;
        std::optional<PlayDecisionGraphNavigationRequest> playDecisionGraphNavigation;
        std::optional<AI::AgentHandle> visiblePlayDecisionInspector;
        std::optional<EditorPlayDecisionDebugCommand> playDecisionDebugCommand;
        std::optional<DocumentInstanceId> documentMoveBefore;
        std::optional<PrefabDocumentFence> prefabFence;
        std::shared_ptr<const DocumentRecoveryRecord> prefabRecovery;
        std::shared_ptr<const PrefabApplyRecoveryCandidate> prefabApplyRecovery;
        std::optional<PrefabSourceEdit> prefabEdit;
        std::shared_ptr<const PrefabExternalComparison> prefabExternalComparison;
        std::optional<std::filesystem::path> prefabSaveDestination;
        PrefabDocumentAction prefabAction{PrefabDocumentAction::Save};
        std::optional<SourceEditingCommand> sourceInteraction;
        std::optional<SourceLanguageIntent> sourceLanguageIntent;
        std::optional<SourceCompletionIntent> sourceCompletionIntent;
        std::optional<SourceReferenceIntent> sourceReferenceIntent;
        std::optional<SourceSymbolIntent> sourceSymbolIntent;
        std::optional<SourceCodeActionIntent> sourceCodeActionIntent;
        std::shared_ptr<const SourceReviewOverlay> sourceReview;
        bool sourceTextInputOwned{}; /**< Current-frame ownership, independent of whether text changed. */
        std::optional<SourceSaveRequest> sourceSave;
        SourceCloseDecision sourceCloseDecision{SourceCloseDecision::Cancel};
        UiCanvasDocumentStateId uiCanvasState;
        std::shared_ptr<const DocumentRecoveryRecord> uiCanvasRecovery;
        Runtime::Ui::UiElementId uiCanvasElement;
        Runtime::Ui::UiElementKind uiCanvasKind{Runtime::Ui::UiElementKind::Panel};
        std::optional<UiCanvasPreviewState> uiCanvasPreviewState;
        Runtime::Ui::UiLogicalPoint uiCanvasLayoutDelta;
        std::optional<UiCanvasMoveElement> uiCanvasMove;
        std::optional<UiCanvasSetPresentation> uiCanvasPresentation;
        std::uint64_t uiCanvasSelectionRevision{};
        Runtime::Ui::UiDocumentRevision uiCanvasDocumentRevision;
        Assets::AssetRegistryRevision uiCanvasInspectorAssets;
        Runtime::Ui::RuntimeStyleGeneration uiCanvasInspectorStyles;
        std::uint64_t uiCanvasInspectorResourcePublication{};
        Runtime::Ui::RuntimeStyleAssetId uiCanvasTheme;
        std::optional<BlackboardWorkspaceRequest> blackboard;
        std::optional<EnvironmentQueryCreationRequest> newEnvironmentQuery;
        std::optional<BlackboardCreationRequest> newBlackboard;
        std::optional<StateMachineCreationRequest> newStateMachine;
        std::optional<TaskDecisionCreationRequest> newTaskDecision;
        std::optional<SequenceTimelineState> sequenceTimeline;
        std::optional<PCGEditorRequest> pcgRequest;
        std::optional<EditorMenuInvocation> menuInvocation = std::nullopt;
        std::optional<ObjectSelectionRequest> objectSelection = std::nullopt;
        std::optional<PrefabHierarchyCommand> prefabHierarchy;
        std::optional<PrefabCreationIntent> prefabCreation;
        std::optional<int> targetIndex = std::nullopt;
        std::optional<SceneObjectId> objectPayload = std::nullopt;
        std::optional<Runtime::PrimitiveId> primitivePayload = std::nullopt;
        std::optional<Math::Transform> transformPayload = std::nullopt;
        std::optional<std::vector<SceneObjectTransformUpdate>> transformUpdates = std::nullopt;

        /** @brief Explicit local decision for the exact currently displayed review. */
        struct AgentSceneReviewDecision final {
            enum class Action : std::uint8_t { Discard, ConfirmImpact, Apply };
            std::uint64_t id{};
            Action action{Action::Discard};
        };

        std::optional<AgentSceneReviewDecision> agentSceneReviewDecision;
        std::optional<ViewportPickRequest> viewportPickPayload = std::nullopt;
        std::optional<EditorViewportNavigationDelta> viewportNavigationPayload = std::nullopt;
        std::optional<EditorViewportAxisView> viewportAxisPayload = std::nullopt;
        std::optional<Runtime::CameraProjection> viewportProjectionPayload = std::nullopt;
        std::optional<Runtime::CameraComponent> cameraPayload = std::nullopt;
        std::optional<Runtime::LightComponent> lightPayload = std::nullopt;
        std::optional<Runtime::TriggerVolumeComponent> triggerVolumePayload = std::nullopt;
        std::optional<PhysicsInspectorRequest> physicsPayload;
        std::optional<NavigationInspectorRequest> navigationPayload;
        std::optional<ColliderViewportRequest> colliderPayload;
        std::optional<Runtime::AudioSourceComponent> audioSourcePayload = std::nullopt;
        std::optional<Runtime::CharacterControllerComponent> characterPayload = std::nullopt;
        std::optional<Runtime::AudioListenerComponent> audioListenerPayload;
        std::optional<DocumentRevision> audioPreviewRevision;
        std::optional<AudioComponentPreviewOutputSwitch> audioPreviewOutputSwitch;
        std::optional<SceneObjectEditorState> editorStatePayload = std::nullopt;
        std::optional<ComponentType> componentTypePayload = std::nullopt;
        std::optional<Gameplay::BehaviorTypeId> behaviorTypePayload = std::nullopt;
        std::optional<Gameplay::BehaviorComponent> behaviorPayload = std::nullopt;
        std::optional<InspectorExtensionEdit> inspectorEdit;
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
        std::optional<EnvironmentQueryEditRequest> environmentQueryEdit;
        std::optional<StateMachineEditRequest> stateMachineEdit = std::nullopt;
        std::optional<BehaviorTreeEditRequest> behaviorTreeEdit = std::nullopt;
        std::optional<UtilityGraphEditRequest> utilityGraphEdit = std::nullopt;
        std::optional<DecisionGraphLayoutRequest> decisionLayoutEdit = std::nullopt;
        std::optional<DecisionExternalRequest> decisionExternal;
        std::optional<DecisionDiagnosticKeyRequest> decisionDiagnosticKey;
        std::optional<DecisionGraphDocumentFence> decisionGraphFence;
        std::shared_ptr<const DocumentRecoveryRecord> decisionGraphRecovery;
        std::optional<DiagnosticSourceRequest> diagnosticSource = std::nullopt;
        std::optional<CreateGameplayBehaviorRequest> gameplayBehaviorRequest = std::nullopt;
        std::optional<AssetSceneDropRequest> assetSceneDrop = std::nullopt;
        std::shared_ptr<const SourceReviewApplication> sourceReviewApplication;
        SourceEditBatch sourceReviewUndo;
        SourceDocumentSnapshot sourceReviewDraftUndo;
        std::shared_ptr<const SourceFileReviewBatch> sourceReviewDraftGroupUndo;
        SourceDocumentSnapshot sourceReviewRenameUndo;
        SourceDocumentSnapshot sourceReviewDeleteUndo;
        CancellationToken sourceReviewLifetime;
        std::shared_ptr<const Proposals::SourceReviewAudit> sourceReviewValidationAudit;
        std::uint64_t playDecisionDiagnosticSequence{};
    };
}  // namespace Horo::Editor
