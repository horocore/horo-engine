#pragma once

#include "Horo/Editor/EditorMenuModel.h"
#include "Horo/Editor/EditorServiceRegistry.h"
#include "Horo/Editor/EditorStatusBarModel.h"
#include "Horo/Editor/GuiRoute.h"
#include "Horo/Editor/GuiScreen.h"
#include "Horo/Editor/ScreenRegistry.h"
#include "Horo/Editor/WorkspacePanelRegistry.h"
#include "Horo/Extensions/ExtensionCapabilityAdmission.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Runtime/RuntimeDispatchEvidence.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Horo::Assets {
    class AssetImporterCatalog;
    class AssetImporterCatalogSnapshot;
}  // namespace Horo::Assets

namespace Horo::Gameplay {
    class GameModuleRetirementQueue;
}

namespace Horo::Security {
    class NativeArtifactGate;
}

namespace Horo {
    class EngineDataBus;
    class DurableFileSystem;
    class NativeDialogs;
}  // namespace Horo

namespace Horo::Input {
    class InputRouter;
}  // namespace Horo::Input

namespace Horo::Extensions {
    class ExtensionInventory;
    class ExtensionMarketplaceService;
    class ExtensionManager;
    class NativeExtensionServiceHost;
    class ScriptModuleHostServices;
    class ApplicationCapabilityRegistry;
    class BackendServiceRegistry;
    class ScriptInvocationRegistry;
    class EditorActivityHost;
    class EditorPageHost;
    class EditorInspectorHost;
    class EditorViewportHost;
}  // namespace Horo::Extensions

namespace Horo::Editor {

    namespace Detail {
        class EditorControlMetadataCapture;
    }

    struct EditorGuiContext;
    class EditorModal;
    class EditorModalHost;
    class EditorSettingsService;
    class LocalizationService;
    class ProjectCreationService;
    class RendererAvailabilitySnapshot;
    class EditorStatusBar;
    class SettingsModal;
    class EditorPageFileStore;
    class EditorPageThemeCapture;

    /**
     * @file GuiScreenHost.h
     * @brief Top-level screen host, route navigation, and leave-guard contracts.
     */

    /** @brief Controlled process-level request to rebuild the editor with a project's renderer composition. */
    struct EditorRendererRestartRequest {
        std::string backendId;
        std::string projectRoot;
        std::string projectName;
    };

    /** @brief Application-owned retirement at the screen host's owner-thread boundaries. */
    class IGuiScreenHostRetirement {
    public:
        virtual ~IGuiScreenHostRetirement() = default;

        /** @brief Shares the application's native gameplay retirement owner with workspace composition. */
        [[nodiscard]] virtual std::shared_ptr<Gameplay::GameModuleRetirementQueue> GameplayModules() const noexcept = 0;
        /** @brief Retries native retirement before ordinary updates and legacy fixed updates. */
        virtual void DrainModules() = 0;
        /** @brief Advances deferred work once per ordinary update without waiting for workers. */
        virtual void PollDeferred() = 0;
        /** @brief Checks whether application close may be committed. @return Original failure while work retains native ownership. */
        [[nodiscard]] virtual Result<void> CloseModules() = 0;
        /** @brief Runs the pre-join shutdown boundary after screens and extensions have left. */
        virtual void Shutdown() noexcept = 0;
    };

    /** @brief Creates the product's XR Setup modal using the application's existing service borrows. */
    using GuiScreenHostXrSetupFactory = std::unique_ptr<EditorModal> (*)(const EditorGuiContext &, const EditorServiceRegistry &);

    /** @brief Composes project-scoped importers over the published shell importer catalog. */
    using GuiScreenHostImporterComposer = std::function<
        Result<std::shared_ptr<const Assets::AssetImporterCatalogSnapshot>>(const std::filesystem::path &,
                                                                            std::shared_ptr<const Assets::AssetImporterCatalogSnapshot>)>;

    /**
     * @brief Application composition for the screen host, with explicit borrowed services and transferred values.
     * @details References and optional service pointers remain application-owned and must outlive the host.
     * Registry values are transferred into the host. The shared artifact gate retains verification authority;
     * an absent gate leaves native package admission fail closed. No registration occurs while constructing this value.
     */
    struct GuiScreenHostComposition {
        EditorModalHost &modalHost;
        EditorSettingsService &settingsService;
        LocalizationService &localization;
        EngineDataBus &engineEvents;
        ProjectCreationService &creationService;
        JobSystem &jobs;
        Input::InputRouter &inputRouter;
        const RendererAvailabilitySnapshot &rendererAvailability;
        ScreenRegistry screenRegistry;
        WorkspacePanelRegistry workspacePanelRegistry;
        std::uintptr_t logoTexture{}; /**< Renderer-owned identity borrowed by the host. */
        Extensions::ExtensionInventory *extensionInventory{};
        Extensions::ExtensionMarketplaceService *extensionMarketplace{};
        NativeDialogs *nativeDialogs{};
        std::shared_ptr<const Security::NativeArtifactGate> extensionArtifactGate;
        DurableFileSystem *extensionSettingsFiles{};     /**< Explicit application-owned durable storage; absence disables native pages. */
        std::filesystem::path extensionUserSettingsRoot; /**< Resolved user settings root, never inferred from a provider. */
        Extensions::ExtensionAdmissionPolicy
            extensionUiPolicy; /**< Explicit advanced presentation grant; no document/resource authority. */
        Extensions::ExtensionAdmissionPolicy extensionPagePolicy; /**< Application-sealed permission evidence. */
        Extensions::ExtensionAdmissionPolicy
            extensionInspectorPolicy;                                /**< Explicit inspector/drawer grants; no configuration write grant. */
        Extensions::ExtensionAdmissionPolicy extensionServicePolicy; /**< Explicit native scalar-service permission approval. */
        Extensions::ExtensionAdmissionPolicy extensionViewportPolicy; /**< Explicit viewport and transform grants. */
        IGuiScreenHostRetirement *retirement{};                       /**< Optional owner-thread application retirement authority. */
        GuiScreenHostXrSetupFactory createXrSetupModal{};             /**< Optional product-provided XR Setup presentation. */
        const GuiScreenHostImporterComposer *composeImporters{};      /**< Optional borrowed project importer composition. */
        Runtime::RuntimeDispatchSource dispatchSource; /**< Actual application scheduler issuer; no numeric reconstruction. */
    };

    /**
     * @brief Coordinates top-level screens, route transitions, and leave guards.
     */
    class GuiScreenHost {  // NOSONAR(cpp:S1820, cpp:S1448)
    public:
        /**
         * @brief Constructs the screen host from one explicit application composition.
         * @param context Immutable GUI context borrowed until host destruction.
         * @param composition Service borrows and owned registry/verification inputs; all borrowed services must outlive the host.
         */
        explicit GuiScreenHost(const EditorGuiContext &context, GuiScreenHostComposition composition);

        ~GuiScreenHost();

        GuiScreenHost(const GuiScreenHost &) = delete;
        GuiScreenHost &operator=(const GuiScreenHost &) = delete;
        GuiScreenHost(GuiScreenHost &&) = delete;
        GuiScreenHost &operator=(GuiScreenHost &&) = delete;

        /**
         * @brief Constructs and enters the initial route after composition has registered every borrowed service.
         * @param initialRoute Initial typed route to activate.
         * @return Success when the initial screen entered, or a typed lifecycle/navigation failure.
         */
        [[nodiscard]] Result<void> Start(GuiRoute initialRoute);

        /** @brief Leaves and destroys the active screen exactly once, then revokes borrowed services. */
        void Shutdown() noexcept;

        /** @brief Reports whether deterministic shutdown already revoked the host. */
        [[nodiscard]] bool IsShutdown() const noexcept;

        /**
         * @brief Requests navigation to a new top-level route.
         * @param destination Target route.
         * @return Success when accepted. Requests made from a screen callback are queued until that callback returns.
         */
        Result<void> Navigate(GuiRoute destination);

        /**
         * @brief Requests application close, passing through leave guards.
         * @return Success if allowed, or error if blocked/denied.
         */
        Result<void> RequestCloseApplication();

        /** @brief Returns the application retirement owner for workspace modules, or null when no owner is composed. */
        [[nodiscard]] std::shared_ptr<Gameplay::GameModuleRetirementQueue> GameplayRetirements() const noexcept;

        /** @brief Returns the currently active route. */
        [[nodiscard]] const GuiRoute &ActiveRoute() const noexcept;

        /** @brief Reports whether application exit has been approved and requested. */
        [[nodiscard]] bool IsApplicationCloseRequested() const noexcept;

        /** @brief Requests a controlled renderer-session restart before opening a project. */
        [[nodiscard]] Result<void> RequestRendererRestart(EditorRendererRestartRequest request);

        /** @brief Forces process shutdown after an unrecoverable renderer or platform failure. */
        void RequestFatalShutdown() noexcept;

        /** @brief Returns the pending renderer-session restart, if any. */
        [[nodiscard]] const std::optional<EditorRendererRestartRequest> &RendererRestartRequest() const noexcept;

        /** @brief Sets active project creation operation ID being tracked across route transitions. */
        void SetActiveCreationId(std::optional<ProjectCreationOperationId> id) noexcept;

        /** @brief Returns active project creation operation ID if one is currently tracked. */
        [[nodiscard]] std::optional<ProjectCreationOperationId> GetActiveCreationId() const noexcept;

        /** @brief Sets the current project root for import/file operations. */
        void SetCurrentProjectRoot(const std::filesystem::path &root);

        /** @brief Returns the current project root, or current_path() as fallback. */
        [[nodiscard]] std::filesystem::path CurrentProjectRoot() const noexcept;
        /** @brief Captures the host catalog and active importers for the requested project.
         * @param root Exact project root of the operation.
         * @return Immutable importer catalog for this operation, or a composition error.
         */
        [[nodiscard]] Result<std::shared_ptr<const Assets::AssetImporterCatalogSnapshot>> AcquireImporterCatalog(
            const std::filesystem::path &root) const;

        /** @brief Polls the borrowed update session on the owner thread, updates the screen, and checks pending leave dialogs. */
        void OnUpdate(float dt);

        /** @brief Offers the committed routed snapshot to the active screen before fixed simulation. */
        void OnInputSnapshot();

        /**
         * @brief Routes one host fixed tick to the active screen.
         * @param simulationTick Monotonic simulation tick identity.
         * @param fixedDeltaSeconds Duration of the fixed tick in seconds.
         */
        void OnFixedUpdate(std::uint64_t simulationTick, double fixedDeltaSeconds);

        /** @brief Binds an initially absent issuer exactly once, on its idle owner thread before fixed execution. */
        [[nodiscard]] Result<void> BindRuntimeDispatch(Runtime::RuntimeDispatchSource source);

        /** @brief Reserves the active screen for one genuine scheduler fixed attempt. */
        [[nodiscard]] Result<void> OnRuntimeFixedUpdate(const Runtime::FixedStepContext &context);

        /** @brief Forwards an authenticated deferred lifecycle cutoff to the active screen.
         * @param context Current frame issued by the bound runtime.
         */
        void OnRuntimeSceneCutoff(const Runtime::FrameContext &context);
        /** @brief Prepares that same screen while its dispatch is still uncommitted. */
        [[nodiscard]] Result<void> PrepareRuntimeFixedCommit(const Runtime::FixedStepContext &context);
        /** @brief Publishes after the actual scheduler commitment; defers all navigation and destruction. */
        void CommitRuntimeFixedUpdate(const Runtime::FixedStepContext &context) noexcept;
        /** @brief Releases the exact staged attempt without executing navigation callbacks. */
        void AbortRuntimeFixedUpdate(const Runtime::FixedStepContext &context) noexcept;

        /** @brief Renders the active screen and any active leave-resolution modals. */
        void Draw();

        /**
         * @brief Routes a platform-neutral application menu invocation through host navigation and the active screen.
         * @param invocation Invocation selected by the user.
         */
        void DispatchMenuInvocation(const EditorMenuInvocation &invocation);

        /** @brief Returns mutable service registry used for dependency injection. */
        [[nodiscard]] EditorServiceRegistry &Services() noexcept;

        /** @brief Returns const service registry used for dependency injection. */
        [[nodiscard]] const EditorServiceRegistry &Services() const noexcept;

        /** @brief Returns mutable screen factory registry. */
        [[nodiscard]] ScreenRegistry &Screens() noexcept;

        /** @brief Returns const screen factory registry. */
        [[nodiscard]] const ScreenRegistry &Screens() const noexcept;

        /** @brief Returns the host-owned registry used by built-ins, modules, and plugin adapters. */
        [[nodiscard]] EditorStatusItemRegistry &StatusItems() noexcept;

        /** @brief Handles files dropped onto the editor window, dispatching to the import modal. */
        void HandleDropFiles(const std::vector<std::filesystem::path> &files);

        /** @brief Returns the host-owned status-item registry for read-only inspection. */
        [[nodiscard]] const EditorStatusItemRegistry &StatusItems() const noexcept;

    private:
        /** @brief Creates settings with the active navigation borrow and explicitly composed extension page authority.
         * @pre The composed settings service is available.
         * @return An owned modal with admission diagnostics retained for presentation.
         */
        [[nodiscard]] std::unique_ptr<SettingsModal> CreateSettingsModal();
        /** @brief Opens settings with navigation, collision and extension authorities. */
        void OpenEditorSettingsModal();
        /** @brief Registers the already-initialized host and borrowed application services without activating native packages. */
        void RegisterApplicationServices(const GuiScreenHostComposition &composition);
        /** @brief Creates and activates extension/importer owners in their existing rollback and destruction order. */
        void InitializeExtensions(const GuiScreenHostComposition &composition);
        void InitializeExtensionServices(const GuiScreenHostComposition &composition, std::vector<std::string> &capabilities);
        /** @brief Composes the explicit scoped page store and actual current-theme projection before advertising native page capability. */
        void InitializeExtensionPages(const GuiScreenHostComposition &composition, std::vector<std::string> &capabilities);
        /** @brief Composes copied declarative inspector authority and actual owner theme before extension activation. */
        void InitializeExtensionInspectors(const GuiScreenHostComposition &composition, std::vector<std::string> &capabilities);
        /** @brief Publishes initial status items after extension composition and status-bar ownership are established. */
        void InitializeStatusItems(const RendererAvailabilitySnapshot &rendererAvailability);
        [[nodiscard]] Result<void> CheckNavigationAdmission(const GuiRoute &destination) const;
        Result<void> ExecuteLeaveCheckAndCommit(const LeaveTarget &target);
        Result<void> CommitApplicationClose();
        void FlushPendingNavigation();
        void CommitRoute(GuiRoute destination);

        /** @brief Binds project-scoped extension storage and recording to the same workspace root. */
        void SetWorkspaceProject(const std::filesystem::path &root);
        [[nodiscard]] Result<void> EnterScreen(GuiScreen &screen, const GuiRoute &route);
        void PresentLeaveDialog(const LeaveRequirement &requirement, const LeaveTarget &target);
        void ExecuteLeaveResolution(LeaveAction action, const LeaveRequirement &requirement, const LeaveTarget &target);
        std::unique_ptr<GuiScreen> CreateScreen(const GuiRoute &route);

        /** @brief Refreshes the common extension theme, pumps page results and opens prepared settings when the modal host is available. */
        void UpdateExtensionPages();
        void UpdateBuildStatus(float dt);
        void UpdateExtensionCommands();
        void ShutdownExtensions() noexcept;
        [[nodiscard]] bool MatchesFixedAttempt(const Runtime::FixedStepContext &context) const noexcept;
        void ReleaseFixedAttempt() noexcept;

        const EditorGuiContext &context_;
        std::unique_ptr<Detail::EditorControlMetadataCapture> controlMetadata_;
        EditorModalHost *modalHost_;
        Input::InputRouter *inputRouter_;
        EditorSettingsService *settingsService_;
        LocalizationService *localization_;
        EngineDataBus *engineEvents_;
        std::uintptr_t logoTexture_{0};
        Extensions::ExtensionInventory *extensionInventory_{};
        Extensions::ExtensionMarketplaceService *extensionMarketplace_{};
        NativeDialogs *nativeDialogs_{};

        EditorServiceRegistry services_;
        ScreenRegistry screenRegistry_;
        WorkspacePanelRegistry workspacePanelRegistry_;
        EditorStatusItemRegistry statusItemRegistry_;
        std::unique_ptr<EditorStatusBar> statusBar_;
        std::vector<std::string_view> activeStatusPanelIds_;

        JobSystem m_importJobs{JobSystemConfig{.workerCount = 1}};
        std::unique_ptr<Assets::AssetImporterCatalog> importerCatalogCandidate_;
        std::shared_ptr<Extensions::EditorActivityHost> editorActivityHost_;
        std::uint64_t extensionCommandRevision_{};
        std::vector<std::string> extensionThemeIds_;
        std::unique_ptr<EditorPageFileStore> extensionPageStore_;
        std::unique_ptr<EditorPageThemeCapture> extensionPageTheme_;
        std::shared_ptr<Extensions::EditorPageHost> editorPageHost_;
        std::shared_ptr<Extensions::EditorInspectorHost> editorInspectorHost_;
        std::shared_ptr<Extensions::EditorViewportHost> editorViewportHost_;
        std::shared_ptr<Extensions::ApplicationCapabilityRegistry> extensionCapabilities_;
        std::shared_ptr<Extensions::BackendServiceRegistry> extensionBackendServices_;
        std::shared_ptr<Extensions::ScriptInvocationRegistry> extensionScriptInvocations_;
        std::shared_ptr<Extensions::NativeExtensionServiceHost> extensionServices_;
        std::shared_ptr<Extensions::ScriptModuleHostServices> moduleScriptServices_;
        std::unique_ptr<Extensions::ExtensionManager> extensionManager_;
        std::shared_ptr<const Assets::AssetImporterCatalogSnapshot> importerCatalog_;

        GuiRoute activeRoute_{GuiRouteKind::Welcome, WelcomeRouteParameters{}};
        GuiRouteRevision activeRevision_{0};

        IGuiScreenHostRetirement *retirement_;
        GuiScreenHostXrSetupFactory createXrSetupModal_;
        const GuiScreenHostImporterComposer *composeImporters_;
        std::unique_ptr<GuiScreen> activeScreen_;
        Runtime::RuntimeDispatchSource dispatchSource_;
        Runtime::RuntimeDispatchEvidence fixedEvidence_;
        Runtime::RuntimeDispatchFacts fixedFacts_;
        GuiScreen *fixedScreen_{}; /**< Borrow protected by deferral of all screen replacement/destruction. */
        bool fixedPrepared_{};
        bool shutdownPending_{};
        std::optional<GuiRoute> pendingNavigation_;
        std::optional<ProjectCreationOperationId> activeCreationId_;
        std::optional<EditorRendererRestartRequest> rendererRestartRequest_;
        std::filesystem::path currentProjectRoot_;
        std::optional<std::uint64_t> nativeBuildSession_;
        bool closeRequested_{false};
        bool gameplayClosePending_{};
        bool navigationBusy_{false};
        bool isScreenCallbackActive_{false};
        bool started_{false};
        bool shutdown_{false};

        std::optional<LeaveRequirement> pendingRequirement_;
        std::optional<LeaveTarget> pendingTarget_;
        std::size_t resolutionAttemptCount_{0};
        float buildStatusElapsed_{}; /**< Host-owned polling remains active after the build modal closes. */
    };

}  // namespace Horo::Editor
