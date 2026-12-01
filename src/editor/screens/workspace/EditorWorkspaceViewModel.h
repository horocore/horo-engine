#pragma once

#include "editor/core/workspace/NavigationInspectorRequest.h"

#include "editor/core/workspace/PhysicsInspectorChoices.h"

#include "editor/screens/workspace/prefab/PrefabReviewState.h"
#include "EditorPlayInspection.h"
#include "EditorPlayState.h"
#include "Horo/AI/AISceneComponents.h"
#include "Horo/AI/DecisionControl.h"
#include "Horo/AI/DecisionNodeRegistration.h"
#include "Horo/AI/EnvironmentQueryAuthoring.h"
#include "Horo/PCG/PCGNodeCatalog.h"
#include "Horo/Editor/ActivityBarLayout.h"
#include "Horo/Editor/AudioComponentPreview.h"
#include "Horo/Editor/BlackboardSchemaDocument.h"
#include "Horo/Editor/DocumentRecoveryRecord.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorMenuModel.h"
#include "Horo/Editor/EditorWorkspaceEvents.h"
#include "Horo/Editor/NavigationInspector.h"
#include "Horo/Editor/PartitionedWorldWorkspace.h"
#include "Horo/Editor/PhysicsInspector.h"
#include "Horo/Editor/SequenceDocument.h"
#include "Horo/Editor/SourceDocumentTypes.h"
#include "Horo/Editor/UiCanvasDocument.h"
#include "Horo/Editor/UiInspectorResources.h"
#include "Horo/Foundation/ProcessDataImport.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "Horo/Editor/WorldStreamingPreview.h"
#include "Horo/Foundation/Result.h"
#include "editor/core/document/EditorDocumentRevision.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/core/project_model/SceneObjectPreview.h"
#include "editor/language/LanguageResult.h"
#include "editor/project_model/EditorTransformTool.h"
#include "editor/project_model/EditorViewportModel.h"
#include "editor/screens/workspace/ai/AiAssetCreationRequests.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocument.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionStateMachineAuthoring.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryDocumentFence.h"
#include "editor/screens/workspace/docking/BuildDiagnosticNavigation.h"
#include "editor/screens/workspace/assets/AssetSceneDrop.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserModel.h"
#include "editor/screens/workspace/extensions/InspectorProviderApproval.h"
#include "editor/screens/workspace/gameplay/GameplayBehaviorRequest.h"
#include "editor/screens/workspace/source/SourceCodeActionIntent.h"
#include "editor/screens/workspace/panels/input_mapping/GyroscopeBindingEditRequest.h"
#include "editor/screens/workspace/panels/viewport/visualizers/light/ViewportLightPresentation.h"
#include "editor/screens/workspace/pcg/PCGWorkspaceTypes.h"
#include "editor/screens/workspace/prefab/document/PrefabDocumentPresentation.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyCommand.h"
#include "editor/document/WorldLayerIntent.h"
#include "editor/source_editor/HoroScriptAuthoringConfig.h"
#include "editor/ui/UiCanvasPreview.h"

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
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

namespace Horo::Editor {
    struct PrefabCreationOutcome;
    class SourceReviewOverlay;
    struct SourceReviewApplication;

    namespace Proposals {
        struct SourceReviewAudit;
    }
    class TerrainDocumentHost;
    struct PrefabApplyRecoveryCandidate;

    struct TerrainToolCommand;
    struct TerrainToolSelection;
    enum class BottomDockMode {
        Full,
        Split,
    };

    enum class SideDockMode {
        Full,
        Split,
    };

    /** @brief One result set and the exact presentation that requested it. */
    struct SourceLanguageCompletions final {
        SourceDocumentSnapshot source;
        SourceEditingView view;
        Language::LanguageCompletions completions;
        bool fromScriptModule{};
    };

    /** @brief Hover text associated with the current source and caret. */
    struct SourceLanguageHover final {
        SourceDocumentSnapshot source;
        SourceEditingView view;
        std::string text;
        bool fromScriptModule{};
    };

    /** @brief Project references returned for one exact source publication and selection. */
    struct SourceLanguageReferences final {
        SourceDocumentSnapshot source;
        SourceEditingView view;
        Language::LanguageNavigation navigation;
    };

    /** @brief Symbol list tied to the source bytes used to project its ranges. */
    struct SourceLanguageSymbols final {
        SourceDocumentSnapshot source;
        Language::LanguageSymbols symbols;
    };

    /** @brief Inert code actions for an exact source selection. */
    struct SourceLanguageCodeActions final {
        SourceDocumentSnapshot source;
        SourceEditingView view;
        Language::LanguageCodeActions actions;
    };

    enum class SourceLanguageStatusKind : std::uint8_t {
        Waiting,
        Refused,
        NoDefinition,
        NoReferences,
        NoDocumentSymbols,
        NoCodeActions,
        NoCompletion,
        NoSymbol,
        ScriptModuleUnavailable
    };

    /** @brief A language request notice only visible on its originating source publication. */
    struct SourceLanguageStatus final {
        SourceDocumentSnapshot source;
        SourceLanguageStatusKind kind{};
    };

    /** @brief Result of checking a saved query against the application's current descriptor registry. */
    enum class QueryDescriptorAvailability : std::uint8_t {
        RegistryUnavailable,
        Incompatible,
        Validated
    };

    /** @brief Owner-published state of a read-only Scene preview. */
    enum class EnvironmentQueryPreviewStatus : std::uint8_t {
        Idle,
        Running,
        Ready,
        Stale,
        Cancelled,
        Failed
    };

    /** @brief Exact authored Scene and installed preview scene pinned before worker submission. */
    struct EnvironmentQueryPreviewScene final {
        DocumentRevision document;
        SceneObjectId anchor;
        Runtime::SceneRuntimeId runtime;
        std::uint64_t structure{};
        std::optional<SceneObjectId> target; /**< The distinct secondary Scene selection when required by the query. */
    };

    /** @brief Workspace-only evidence, with no runtime apply or navigation capability. */
    struct EnvironmentQueryPreviewView final {
        EnvironmentQueryPreviewStatus status{EnvironmentQueryPreviewStatus::Idle};
        EnvironmentQueryPreviewScene scene;
        std::shared_ptr<const AI::QueryDebugSnapshot> snapshot;
        std::optional<Error> diagnostic;
    };

    /** @brief An immutable, registered Environment Query source in a normal workspace document. */
    struct EnvironmentQueryWorkspaceDocument final {
        DocumentIdentity identity;
        Assets::AssetId asset;
        Sha256Digest source;
        std::shared_ptr<const AI::EnvironmentQueryAsset> query;
        QueryDescriptorAvailability descriptors{QueryDescriptorAvailability::RegistryUnavailable};
        EnvironmentQueryPreviewView preview;
        std::optional<AI::BuiltinPointQuerySettings> settings;
        std::optional<AI::BuiltinPerceptionQuerySettings> perception;
        std::uint64_t revision{1};
        bool dirty{};
        bool canUndo{};
        bool canRedo{};
        bool conflict{};
        std::optional<Error> diagnostic;
        std::shared_ptr<const DocumentRecoveryRecord> recovery;
        std::shared_ptr<const AI::QuerySchemaRegistry> authoringSchema;
    };

    /** @brief Workspace-owned source lease and separate transient presentation state. */
    struct SequenceWorkspaceDocument {
        std::shared_ptr<const SequenceDocument> source;
        SequenceTimelineState timeline;
    };

    /** @brief Workspace-only preview session and its correlated immutable layout result or typed diagnostic. */
    struct UiCanvasPreviewPresentation final {
        UiCanvasPreviewState state;
        std::optional<UiCanvasPreview> layout;
        std::optional<UiCanvasPreviewBox> selectedLayout;
        std::optional<Error> diagnostic;
        std::optional<Runtime::Ui::UiDiagnosticRecord> problem;
        Runtime::Ui::UiStylePropertyId problemStyleProperty;
    };

    /** @brief Cached immutable hierarchy presentation; no source data is rebuilt during drawing. */
    struct UiCanvasWorkspaceDocument final {
        DocumentIdentity identity;
        UiCanvasDocumentStateId state;
        Runtime::Ui::UiElementId root;
        UiCanvasPreviewPresentation preview;
        Runtime::Ui::UiElementId selection;
        std::uint64_t selectionRevision{1};
        Assets::AssetRegistryRevision inspectorAssets;
        Runtime::Ui::RuntimeStyleGeneration inspectorStyles;
        std::uint64_t inspectorResourcePublication{};
        std::shared_ptr<const std::vector<UiInspectorTheme>> inspectorThemes;
        Runtime::Ui::RuntimeStyleAssetId inspectorTheme;
        bool inspectorStylePending{};
        Runtime::Ui::UiDocumentRevision documentRevision;
        std::optional<Runtime::Ui::UiDocumentElement> selectedElement;
        std::vector<UiCanvasHierarchyRow> rows;
        std::string search;
        std::shared_ptr<const DocumentRecoveryRecord> recovery;
        std::optional<Error> diagnostic;
        bool canUndo{};
        bool canRedo{};
        bool dirty{};
    };

    struct TransparentStringHash {
        using is_transparent = void;

        [[nodiscard]] std::size_t operator()(const std::string_view text) const noexcept {
            return std::hash<std::string_view>{}(text);
        }
    };

    /** @brief One exact saved blackboard option available to the initial decision source author. */
    struct DecisionSchemaChoice final {
        Assets::AssetId asset;
        std::string path;
    };

    /** @brief Authoring restrictions derived from the current provider catalog. */
    enum class DecisionPaletteAdmission : std::uint8_t {
        Allowed,
        UnsupportedRole,
        CapabilitiesUnavailable,
        PortWiringRequired,
        UnsupportedProperties,
        ImplementationUnavailable
    };

    /** @brief Inert label, exact identity and authoring status of a registered provider. */
    struct DecisionTaskChoice final {
        AI::DecisionNodeTypeId type;
        AI::DecisionProviderId provider;
        std::uint32_t version{};
        std::string label;
        bool queryOutput{};
        AI::AiCapabilitySet capabilities{};
        AI::DecisionDescriptorSourceKind source{AI::DecisionDescriptorSourceKind::Native};
        AI::DecisionNodeRole role{AI::DecisionNodeRole::Task};
        DecisionPaletteAdmission admission{DecisionPaletteAdmission::Allowed};
        std::vector<AI::BehaviorTreeProperty> editableProperties{};
    };

    struct BlackboardWorkspaceDocument final {
        BlackboardSchemaDocumentSnapshot snapshot;
        std::optional<Error> diagnostic;
        bool usageReviewAvailable{};
        bool reviewingUsages{};
        std::shared_ptr<const Application::BlackboardUsageReview> usageReview;
        std::optional<BlackboardReferenceEditPreview> referencePreview;
        bool referenceEditReady{};
        bool referenceEditStaged{};
        AI::BlackboardKeyId diagnosticKey;
        std::uint64_t diagnosticKeyRequest{};
        std::shared_ptr<const DocumentRecoveryRecord> recovery;
    };

    /** @brief Requests the exact Blackboard target from a published Decision validation finding. */
    struct PlayDecisionGraphFocus final {
        DecisionGraphDocumentFence fence;
        AI::DecisionNodeId node;
        std::uint64_t request{};
    };

    /** @brief Pending project-local Content Browser clipboard operation. */
    enum class ContentBrowserClipboardMode : std::uint8_t {
        None,
        Copy,
        Move,
    };

    /** @brief Read-only projection of the controller-owned Content Browser clipboard. */
    struct ContentBrowserClipboardState {
        ContentBrowserClipboardMode mode{ContentBrowserClipboardMode::None};
        std::string absoluteSourcePath;
    };

    struct NavigationDefinitionEditorState;

    struct NavigationDefinitionEditorTab final {
        DocumentIdentity identity;
        Assets::AssetId asset;
        std::shared_ptr<NavigationDefinitionEditorState> editor;
    };

    struct PhysicsQueryChannelChoice final {
        Physics::PhysicsQueryChannelId id;
        std::string name;
    };

    /** @brief Project-workspace recency keyed by a registered asset identity and type. */
    struct RecentAiAsset final {
        Assets::AssetId asset;
        Assets::AssetTypeId type;
        std::string path;
        bool available{true};
    };

    struct EditorWorkspaceViewModel {  // NOSONAR(cpp:S1820) Comprehensive workspace presentation model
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
        std::optional<SceneObjectId> hierarchyRevealObject;
        DocumentRevision hierarchyRevealRevision{};
        std::optional<SceneObjectId> primarySelection;
        std::vector<SceneObjectId> selectedObjects;
        EditorTransformTool activeTransformTool{EditorTransformTool::Select};

        /** @brief Bounded impact shown beside the transient authored viewport. */
        struct AgentSceneReviewView final {
            /** @brief Names displayed before and after a proposed rename. */
            struct Rename final {
                std::uint64_t object{};
                std::string before;
                std::string after;
            };

            /** @brief Identity and current name of a target proposed for removal. */
            struct Removal final {
                std::uint64_t object{};
                std::string name;
            };

            /** @brief Identity, name and placement of a proposed root object. */
            struct Creation final {
                std::uint64_t object{};
                std::string name;
                Math::Vec3 position;
                std::optional<std::string> primitive;
            };

            /** @brief Effective enabled-state change for an existing light on an authored object. */
            struct Light final {
                std::uint64_t object{};
                std::string name;
                bool enabled{};
            };

            /** @brief Before and after local pose of a target in the validated preview. */
            struct Transform final {
                std::uint64_t object{};
                std::string name;
                Math::Transform before;
                Math::Transform after;
            };

            std::uint64_t id{};
            std::size_t objectCount{};
            std::vector<Rename> renames;
            std::vector<Removal> removals;
            std::vector<Creation> creations;
            std::vector<Light> lights;
            std::vector<Transform> transforms;
            bool requiresSpatialWarning{};
            bool impactConfirmed{};
            bool hasSpatialPreview{};
        };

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

        std::string activeLeftPanelId = "horo.hierarchy";
        std::string activeRightPanelId = "horo.inspector";
        std::string activeLeftTopPanelId;
        std::string activeLeftBottomPanelId;
        std::string activeRightTopPanelId;
        std::string activeRightBottomPanelId;
        SideDockMode leftDockMode = SideDockMode::Full;
        SideDockMode rightDockMode = SideDockMode::Full;
        std::string activeBottomPanelId = "horo.global_dock";
        std::string activeBottomLeftPanelId;
        std::string activeBottomRightPanelId;
        BottomDockMode bottomDockMode = BottomDockMode::Full;
        std::string activeDocumentPanelId = "horo.viewport";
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

        float leftPanelWidth = 268.0F;
        float rightPanelWidth = 300.0F;
        float bottomPanelHeight = 250.0F;

        std::unordered_map<PanelId, WorkspaceDockArea, TransparentStringHash, std::equal_to<>> panelDockAreas;

        ActivityBarLayout activityBarLayout;
        WorkspacePanelHost workspacePanelHost;
    };

}  // namespace Horo::Editor
