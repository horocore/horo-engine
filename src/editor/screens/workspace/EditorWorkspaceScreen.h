#pragma once

/** @file EditorWorkspaceScreen.h
 * @brief Target-private workspace host composition, frame routing and leave lifecycle.
 */
#include "EditorPlayState.h"
#include "EditorWorkspaceView.h"
#include "Horo/Editor/DefaultScreenFactories.h"
#include "Horo/Editor/EditorSurfaceIdentity.h"
#include "Horo/Editor/GuiScreen.h"
#include "Horo/Editor/Localization/LocalizedGui.h"
#include "Horo/Editor/PCGDocumentSessionId.h"
#include "Horo/Editor/SourceDocumentSnapshot.h"
#include "Horo/Editor/UiCanvasDocument.h"
#include "Horo/Editor/WorldDocumentFence.h"
#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Gameplay/GameplayInputAction.h"
#include "Horo/Runtime/Input.h"
#include "ai/queries/EnvironmentQueryDocumentFence.h"
#include "editor/core/document/EditorDocumentRevision.h"
#include "editor/core/project_model/EditorSceneObjectId.h"
#include "editor/input/EditorInputActions.h"
#include "editor/project_model/EditorSelectionModel.h"
#include "editor/project_model/EditorViewportRevision.h"
#include "prefab/document/PrefabDocumentPresentation.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Horo {
    class DurableFileSystem;
    class IBuildOutputQuery;
    class IOperationControl;
    class IOperationQuery;
}  // namespace Horo

namespace Horo::AI {
    class DecisionAssetValidationReport;
}  // namespace Horo::AI

namespace Horo::Application {
    class GameplayBuildService;
    class GameplayTestService;
    class INetworkDebuggerControl;
    class INetworkDebuggerQuery;
    class PlatformServicesProjectSourceSnapshot;
    class ProjectCollisionSettings;
}  // namespace Horo::Application

namespace Horo::Assets {
    class AssetImporterCatalogSnapshot;
    class AssetRegistry;
}  // namespace Horo::Assets

namespace Horo::Log {
    class IStructuredLogQuery;
}  // namespace Horo::Log

namespace Horo::Platform {
    class IProjectReadFiles;
}  // namespace Horo::Platform

namespace Horo::PlatformServices {
    class IPlatformDiagnostics;
}  // namespace Horo::PlatformServices

namespace Horo::Runtime {
    class RuntimeSceneService;
}  // namespace Horo::Runtime

namespace Horo::Editor {
    struct AgentEditorDiagnosticsSnapshot;
    struct CollisionActivationEvidence;
    struct CollisionInventoryEvidence;
    struct EditorGuiContext;
    class EditorModalHost;
    struct EditorPreviewCollisionReceiptSource;
    class EditorServiceRegistry;
    class EditorSettingsService;
    class EditorSnackbarHost;
    class EditorStatusItemRegistry;
    class EditorViewportSceneState;
    class EditorWorkspaceController;
    struct EditorWorkspaceDependencies;
    struct EditorWorkspaceViewCommandData;
    struct NavigationInspectorRequest;
    struct UiCanvasWorkspaceAction;
    struct EditorXrInputPlayerSelection;
    enum class GameplayBehaviorKind;
    class GuiScreenHost;
    class IEditorGuiRenderer;
    class IEditorPlayXrHost;
    class IEditorViewportRenderer;
    class IEditorWorkspaceCommandHost;
    class IXRSimulatorArtifacts;
    struct PCGEditorCatalog;
    struct PCGPreviewInputs;
    struct PrefabApplyRecoveryCandidate;
    class ProjectMutationCoordinator;
    class ProjectOpenService;
    class UiInspectorResources;
    class WorkspacePanelRegistry;
    struct WorkspaceReadSources;
    class XRSimulatorModel;
}  // namespace Horo::Editor

namespace Horo::Editor::WorkspaceScreenDetail {
    class PlatformProjectSettingsOwner;

    struct WorkspacePanelServices {
        XRSimulatorModel *xrSimulator{};
        IEditorGuiRenderer *guiRenderer{nullptr};
        IEditorViewportRenderer *viewportRenderer{nullptr};
        const Log::IStructuredLogQuery *logQuery{nullptr};
        const IBuildOutputQuery *buildOutputQuery{nullptr};
        const Application::GameplayBuildService *gameplayBuilds{nullptr};
        Application::GameplayTestService *gameplayTests{};
        const IOperationQuery *operationQuery{nullptr};
        IOperationControl *operationControl{nullptr};
        const Application::INetworkDebuggerQuery *networkDebuggerQuery{};
        Application::INetworkDebuggerControl *networkDebuggerControl{};
        PlatformServices::IPlatformDiagnostics *platformDiagnostics{};
    };

    struct WorkspaceProjectServices {
        Assets::AssetRegistry *assetRegistry{nullptr};
        CollisionInventoryEvidence *collisionInventory{};
        CollisionActivationEvidence *collisionActivation{};
        const EditorPreviewCollisionReceiptSource *previewCollisionReceipt{};
        const Assets::AssetImporterCatalogSnapshot *importerCatalog{nullptr};
        ProjectMutationCoordinator *mutations{nullptr};
        DurableFileSystem *durableFiles{nullptr};
    };

    struct WorkspacePublishedRevisions {
        DocumentRevision scene{};
        SelectionRevision selection{};
        ViewportRevision viewport{};
        std::uint64_t viewportScene{0};
    };

    /** @brief Borrowed explicit XR host connection; observes the existing Play projection, never owns its state. */
    struct WorkspaceXrPlayConnection final {
        IEditorPlayXrHost *host{};
        const EditorXrInputPlayerSelection *playerSelection{};
        std::optional<EditorPlayState> observed;
        bool attached{};
    };

    /** @brief Workspace-scoped input ownership; frames are released before their context, and the router is borrowed. */
    struct WorkspaceInputState {
        explicit WorkspaceInputState(Input::InputRouter &inputRouter)
            : router(inputRouter),
              context(router.PushContext(Input::InputContextId{kEditorWorkspaceInputContext}, Input::InputContextKind::EditorWorkspace)) {}

        /** @brief Consumes one routed tick and borrows its movement and optional interaction press. */
        [[nodiscard]] std::span<const Gameplay::GameplayInputAction> ConsumeGameplay(Input::SimulationTick tick) noexcept;

        Input::InputRouter &router;
        Input::InputContextToken context;
        Input::GameplayInputFrameBuilder gameplayFrames{Input::ActionId{kGameplayMoveAction}, {}, {}, Input::ActionId{kGameplayInteractAction}};
        std::optional<Input::InputBindingProfile> previousProfile;
        std::optional<Input::BindingProfilePaths> profilePaths;

    private:
        // Keep action identities stable across ticks. An interaction is a pulse, not a synthetic held input.
        std::array<Gameplay::GameplayInputAction, 2> gameplayActions_{{{Gameplay::GameplayActionId{kGameplayMoveAction}},
                                                                       {Gameplay::GameplayActionId{kGameplayInteractAction},
                                                                        1.0F, 0.0F, false, true, false}}};
    };

    /** @brief Borrowed contribution catalogs; application-owned panel/status registrations outlive the screen. */
    struct WorkspaceContributionRegistries final {
        WorkspacePanelRegistry &panels;
        EditorStatusItemRegistry &statusItems;
        bool workspacePersistenceAdmitted{};
    };

    /** @brief Exact pending leave decision captures; borrowed collision authority never extends project lifetime. */
    struct WorkspaceLeaveCapture final {
        /** @brief Requires every prefab owner, source revision and accepted base captured by leave consent. */
        Result<void> ValidateLeavePrefabs(EditorWorkspaceController &controller) const;
        /** @brief Rechecks exact world consent after operations on other owners that may run host callbacks. */
        Result<void> ValidateLeaveWorld(EditorWorkspaceController &controller) const;
        /** @brief Captures the exact cached collision draft for a leave decision. */
        Result<void> CaptureLeaveCollision(EditorWorkspaceController &controller);
        /** @brief Rejects a delayed decision after the collision draft changes. */
        Result<void> ValidateLeaveCollision(EditorWorkspaceController &controller) const;
        /** @brief Captures the exact open graph sessions and revisions for a leave decision. */
        Result<void> CaptureLeavePCGDocuments(EditorWorkspaceController &controller);
        /** @brief Rejects a delayed decision after any graph session or revision changes. */
        Result<void> ValidateLeavePCGDocuments(EditorWorkspaceController &controller) const;

        /** @brief Exact graph identity and revisions covered by a pending leave decision. */
        struct PCGDocumentLeaveFence final {
            DocumentSessionId session;
            std::uint64_t revision{};
            std::uint64_t catalogRevision{};
        };

        std::vector<SourceDocumentSnapshot> sourceDocuments;
        std::vector<UiCanvasDocumentStateId> uiCanvasStates;
        std::vector<PCGDocumentLeaveFence> pcgDocuments;
        std::vector<PrefabDocumentSnapshot> prefabDocuments;
        std::weak_ptr<CollisionProjectSettingsSession> collisionOwner;
        std::shared_ptr<const Application::ProjectCollisionSettings> collisionRoot;
        std::optional<WorldDocumentFence> worldFence;
        std::uint64_t prefabSettingsRevision{};
        std::vector<std::pair<DocumentInstanceId, std::uint64_t>> terrainRevisions;
        std::vector<std::pair<DocumentInstanceId, std::uint64_t>> decisionGraphRevisions;
        std::vector<EnvironmentQueryDocumentFence> environmentQueryRevisions;
    };

    /** @brief Routes source document commands while fencing delayed close decisions to the workspace session. */
    class WorkspaceSourceDocumentCommands final {
    public:
        /** @brief Starts the close-decision lifetime after controller preparation. */
        void BeginSession();
        /** @brief Expires delayed close decisions before the controller is retired. */
        void EndSession();
        /** @brief Routes active source Save/Undo/Redo before scene fallback; the controller may be absent. */
        bool HandleMenuAction(EditorWorkspaceController *controller, const EditorMenuAction action) const;
        /** @brief Borrows the current owner and modal services to capture an exact dirty source revision. */
        bool OpenCloseModal(EditorWorkspaceController &controller, const EditorWorkspaceViewCommandData &command,
                            EditorModalHost &modalHost, const EditorGuiContext &context);
        /** @brief Routes current-frame input through the borrowed workspace owner and input context. */
        void RouteInput(Input::InputRouter &router, const Input::InputContextToken &inputContext,
                        const EditorWorkspaceController &controller, EditorWorkspaceViewCommandData &command) const;

    private:
        std::shared_ptr<const void> closeLifetime_;
    };

    /** @brief Owns workspace presentation and controller lifetime inside the GUI host. */
    class EditorWorkspaceScreen final : public GuiScreen {
    public:
        /** @brief Catalog scope shared by this surface and its view helpers. */
        static constexpr GuiLocalizationScope kTextScope{"workspace"};

        /** @brief Binds borrowed application capabilities before any project activation. */
        explicit EditorWorkspaceScreen(const EditorServiceRegistry &services, PackageWorkspaceAccess packages);
        /** @brief Retires remaining workspace command and XR connections before destroying their owners. */
        ~EditorWorkspaceScreen() override;
        /** @brief Revoke the same admitted project artifact port before retiring its workspace owner. */
        void RevokeSimulatorArtifacts() noexcept;
        /** @brief Restore exactly the previous workspace Input profile before releasing its context. */
        void RestoreWorkspaceInputProfile();
        /** @brief Reports the workspace route identity. */
        ScreenId Id() const override;
        /** @brief Activates a reserved project session after controller preparation. */
        Result<void> OnEnter(const GuiRoute &route) override;
        /** @brief Returns navigation settings from the current controller. */
        Result<NavigationProjectSettingsSession *> NavigationSettings() override;
        Result<std::shared_ptr<PrefabProjectSettingsSession>> PrefabSettings() override;
        /** @brief Opens the existing shared draft with this workspace's exact portable policy publication operations. */
        Result<std::shared_ptr<ConfigurationSettingsSession>> ProjectConfiguration() override;
        /** @brief Updates canonical owners and derived presentation for the current frame. */
        void OnUpdate(float dt) override;
        /** @brief Captures gameplay input only while Play owns simulation. */
        void OnInputSnapshot() override;
        /** @brief Delivers the captured gameplay command to the fixed simulation tick. */
        void OnFixedUpdate(const std::uint64_t simulationTick, const double fixedDeltaSeconds) override;
        [[nodiscard]] Result<void> BindRuntimeDispatch(const Runtime::RuntimeDispatchSource &source) override;
        [[nodiscard]] Result<void> OnRuntimeFixedUpdate(const Runtime::FixedStepContext &context) override;

        /** @copydoc GuiScreen::OnRuntimeSceneCutoff */
        void OnRuntimeSceneCutoff(const Runtime::FrameContext &context) override;
        [[nodiscard]] Result<void> PrepareRuntimeFixedCommit(const Runtime::FixedStepContext &context) override;
        void CommitRuntimeFixedUpdate(const Runtime::FixedStepContext &context) noexcept override;
        void AbortRuntimeFixedUpdate(const Runtime::FixedStepContext &context) noexcept override;
        /** @brief Draws the workspace before routing its current-frame command and input. */
        void Draw(const GuiContentRegion &contentRegion) override;
        /** @brief Collects only currently presented panel identities. */
        void CollectActivePanelIds(std::vector<std::string_view> &output) const override;
        /** @brief Routes application menu commands through the owning document controller. */
        bool HandleMenuInvocation(const EditorMenuInvocation &invocation) override;
        /** @brief Returns the current collision document session. */
        Result<std::shared_ptr<CollisionProjectSettingsSession>> CollisionSettings() override;
        /** @brief Captures exact dirty owners before requesting a leave resolution. */
        LeaveDecision CanLeave(const LeaveTarget &) const override;
        /** @brief Saves canonical owners before retiring their sessions. */
        Result<LeaveDecision> SaveForLeave();
        /** @brief Admits explicit discard through each document owner shutdown. */
        Result<LeaveDecision> DiscardForLeave();
        /** @brief Applies a leave resolution only while the captured owners remain current. */
        Result<LeaveDecision> ResolveLeave(const LeaveTarget &, const LeaveResolution &resolution) override;
        /** @brief Retires project owners and restores borrowed host input state. */
        void OnLeave() override;

    private:
        /** @brief Consumes a saved recording and requests its selection in the current Asset Browser. */
        void RevealSavedRecording();
        /** @brief Queries every canonical authored owner before allowing the workspace leave workflow. */
        bool HasDirtyDocuments() const;
        /** @brief Validates captured leave consent against each independently owned document group. */
        Result<void> ValidateLeaveCapture() const;
        /** @brief Attaches built-in panels before session publication. */
        void AttachWorkspacePanels(std::string_view projectIdentity);
        /** @brief Exposes borrowed command owners after project activation commits. */
        void AttachWorkspaceCommands(std::string projectIdentity);
        /** @brief Drains and revokes this workspace's published commands before owner retirement. */
        void DetachWorkspaceCommands();
        /** @brief Pumps authorized workspace commands before processing normal frame work. */
        void PumpWorkspaceCommands();
        /** @brief Captures bounded Problems rows for the one active Decision Graph document. */
        [[nodiscard]] std::optional<AgentEditorDiagnosticsSnapshot> CaptureEditorDiagnostics();
        /** @brief Cancels a held preview when the active document, its revision or validation changes. */
        void ReconcileEditorDiagnostics();
        /** @brief Revokes this workspace's captured Problems evidence before teardown. */
        void RevokeEditorDiagnostics() noexcept;
        /** @brief Creates the controller under the uncommitted project activation lease. */
        Result<void> InitializeController(const std::filesystem::path &projectRoot);
        /** @brief Binds admitted read and preview owners to the controller's borrowed host services. */
        EditorWorkspaceDependencies BindControllerDependencies(const std::filesystem::path &projectRoot,
                                                               UiInspectorResources *uiInspectorResources, WorkspaceReadSources &&sources,
                                                               PCGEditorCatalog &&catalog, const PCGPreviewInputs &previewInputs) const;
        /** @brief Keeps native dialog input ownership through scene publication. */
        bool SaveSceneAs(const bool copyOnly);
        /** @brief Restores admitted extension surface state before presentation. */
        void RestoreExtensionWorkspace();
        /** @brief Persists only an admitted extension workspace through durable file publication. */
        void SaveExtensionWorkspace();
        /** @brief Opens package preparation with the exact project capability. */
        void OpenPackagesModal();
        /** @brief Opens topology editing only while Play is idle. */
        void OpenPlayTopologyProfilesModal();
        /** @brief Routes the existing packages and Play Save/Load Manager menu actions to real modal owners. */
        [[nodiscard]] bool OpenWorkspaceManager(EditorMenuAction action);
        /** @brief Preserves untitled-scene Save As normalization. */
        [[nodiscard]] EditorMenuAction NormalizeSceneSaveAction(EditorMenuAction action) const;
        /** @brief Routes exact primitive command payloads through the canonical workspace controller. */
        [[nodiscard]] bool HandlePrimitiveMenu(const EditorMenuInvocation &invocation);
        /** @brief Retains the existing source dialog result for Save As and Save Copy As. */
        [[nodiscard]] std::optional<bool> HandleScenePersistenceMenu(EditorMenuAction action);
        /** @brief Dispatches ordinary Save/Undo/Redo through the existing document owner. */
        [[nodiscard]] bool HandleDocumentHistoryMenu(EditorMenuAction action);
        /** @brief Captures the external scene before opening its comparison modal. */
        void OpenSceneComparison();
        /** @brief Shows the exact current prefab conflict as a read-only comparison. */
        void OpenPrefabExternalComparison(const PrefabDocumentFence &fence);
        /** @brief Presents the exact restart recovery candidate and accepts only explicit confirmation from the modal. */
        void OpenPrefabApplyRecovery(const std::shared_ptr<const PrefabApplyRecoveryCandidate> &candidate);
        /** @brief Captures an explicit native path for an exclusive registered prefab Save As fork. */
        void SavePrefabAs(const PrefabDocumentFence &fence);
        /** @brief Opens layer creation over the canonical world document owner. */
        void OpenWorldLayerCreation(const WorldDocumentFence &expected);
        /** @brief Opens the transient captured-subtree workflow under the workspace lifetime fence. */
        void OpenPrefabCreationModal(const SceneObjectId root);
        bool TryOpenCreationModal(const EditorWorkspaceViewCommandData &command);
        bool TryOpenDocumentModal(const EditorWorkspaceViewCommandData &command);
        void DispatchWorkspaceCommand(const EditorWorkspaceViewCommandData &command, const UiCanvasWorkspaceAction *canvasAction,
                                      const NavigationInspectorRequest *navigationRequest);
        void DrawWorkspaceSnackbar();
        void OpenTerrainAssetCreationModal(const EditorWorkspaceViewCommandData &command);
        /** @brief Resolves a contained destination before opening behavior creation. */
        void OpenGameplayBehaviorModal(const GameplayBehaviorKind kind, const std::string &requestedDirectory);
        /** @brief Installs the project profile while retaining the host profile for teardown. */
        void LoadProjectInputProfile(const std::filesystem::path &projectRoot);
        /** @brief Publishes only changed scene and selection revisions. */
        void PublishViewportSceneIfChanged();
        /** @brief Projects document and selection status through registered status items. */
        void UpdateStatusItems();
        /** @brief Attaches the actual existing context after its canonical project input profile is installed. */
        [[nodiscard]] Result<void> AttachXrInput();
        /** @brief Forwards exact canonical Play transitions and stops affected Play on an original host failure. */
        void ObserveXrPlayState();
        /** @brief Revokes Input admission before context/profile retirement; native debt stays application-owned. */
        void DetachXrInput();

        PackageWorkspaceAccess packages_;
        std::optional<PackageWorkspaceDecisionCatalog> packageDecisionCatalog_;
        GuiScreenHost &host_;
        const EditorServiceRegistry &services_;
        EditorModalHost &modalHost_;
        WorkspaceSourceDocumentCommands sourceCommands_;
        std::shared_ptr<const void> workspaceControllerLifetime_;
        const EditorGuiContext &context_;
        WorkspaceContributionRegistries contributions_;
        WorkspaceInputState input_;
        WorkspaceXrPlayConnection xr_;
        EditorWorkspaceView view_;
        EditorViewportSceneState &viewportSceneState_;
        Runtime::RuntimeSceneService &runtimeScene_;
        EditorSettingsService &settings_;
        ProjectOpenService &projectOpenService_;
        std::shared_ptr<const Application::PlatformServicesProjectSourceSnapshot> platformSources_;
        std::shared_ptr<PlatformProjectSettingsOwner> platformSettings_;
        std::shared_ptr<IXRSimulatorArtifacts> simulatorArtifacts_;
        std::shared_ptr<const Platform::IProjectReadFiles> agentProjectFiles_;
        std::string agentProjectReadIdentity_;
        IEditorWorkspaceCommandHost *workspaceCommands_{};

        struct EditorDiagnosticsReview final {
            DocumentInstanceId document;
            std::uint64_t revision{};
            std::shared_ptr<const AI::DecisionAssetValidationReport> validation;
            CancellationSource lifetime;
        };

        std::optional<EditorDiagnosticsReview> editorDiagnosticsReview_;
        std::uint64_t editorDiagnosticsSequence_{};
        WorkspacePanelServices panelServices_{};
        WorkspaceProjectServices projectServices_{};
        WorkspacePublishedRevisions publishedRevisions_{};
        std::unique_ptr<UiInspectorResources> uiInspectorResources_;
        std::unique_ptr<EditorWorkspaceController> controller_;
        mutable WorkspaceLeaveCapture leaveCapture_;
        std::unique_ptr<EditorSnackbarHost> snackbarHost_;
    };
}  // namespace Horo::Editor::WorkspaceScreenDetail
