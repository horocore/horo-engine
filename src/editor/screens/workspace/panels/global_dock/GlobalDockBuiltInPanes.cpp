#include "GlobalDockBuiltInPanes.h"

#include "Horo/Application/GameplayBuildService.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/GuiLiveReload.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "editor/renderer/EditorGuiRenderer.h"
#include "editor/screens/workspace/docking/GlobalDockWorkspaceView.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserPane.h"
#include "editor/screens/workspace/panels/global_dock/panes/audio/GlobalDockAudioPane.h"
#include "editor/screens/workspace/panels/global_dock/panes/build_output/GlobalDockBuildOutputPane.h"
#include "editor/screens/workspace/panels/global_dock/panes/console/GlobalDockConsolePane.h"
#include "editor/screens/workspace/panels/global_dock/panes/mcp/GlobalDockMcpPane.h"
#include "editor/screens/workspace/panels/global_dock/panes/network/GlobalDockNetworkPane.h"
#include "editor/screens/workspace/panels/global_dock/panes/operations/GlobalDockOperationsPane.h"
#include "editor/screens/workspace/panels/global_dock/panes/performance/GlobalDockPerformancePane.h"
#include "editor/screens/workspace/panels/global_dock/panes/physics/GlobalDockPhysicsPane.h"

#include <memory>
#include <string_view>
#include <utility>

namespace Horo::Editor {
    namespace {
        struct BuiltInPaneMetadata {
            std::string_view id;
            std::string_view labelKey;
        };

        [[nodiscard]] constexpr BuiltInPaneMetadata PaneMetadata(const GlobalDockTab tab) noexcept {
            using enum GlobalDockTab;
            switch (tab) {
                case Assets:
                    return {"horo.global_dock.assets", "workspace.global_dock.tab.assets"};
                case Console:
                    return {"horo.global_dock.console", "workspace.global_dock.tab.console"};
                case BuildOutput:
                    return {"horo.global_dock.build_output", "workspace.global_dock.tab.build_output"};
                case Operations:
                    return {"horo.global_dock.operations", "workspace.global_dock.tab.operations"};
                case Mcp:
                    return {"horo.global_dock.mcp", "workspace.global_dock.tab.mcp"};
                case Performance:
                    return {"horo.global_dock.performance", "workspace.global_dock.tab.performance"};
                case Physics:
                    return {"horo.global_dock.physics", "workspace.global_dock.tab.physics"};
                case Audio:
                    return {"horo.global_dock.audio", "workspace.global_dock.tab.audio"};
                case Network:
                    return {"horo.global_dock.network", "workspace.global_dock.tab.network"};
            }
            return {};
        }

        class BuiltInPaneAdapter : public IGlobalDockPane {
        public:
            explicit BuiltInPaneAdapter(const GlobalDockTab tab) : IGlobalDockPane(GlobalDockPanel::kTextScope), tab_{tab} {}

            [[nodiscard]] std::string_view Id() const noexcept override {
                return PaneMetadata(tab_).id;
            }

            [[nodiscard]] std::string_view LabelKey() const noexcept override {
                return PaneMetadata(tab_).labelKey;
            }

        private:
            GlobalDockTab tab_;
        };

        template <typename Pane> class PaneAdapter final : public BuiltInPaneAdapter {
        public:
            using BuiltInPaneAdapter::BuiltInPaneAdapter;

            void Draw(const GlobalDockPaneDrawContext &context) override {
                GuiLive::Invoke<&Pane::Draw>(context.gui.theme.liveReload, pane_, context.contentOrigin, context.contentWidth, context.gui);
            }

        private:
            Pane pane_;
        };

        class AssetPaneAdapter final : public BuiltInPaneAdapter {
        public:
            using BuiltInPaneAdapter::BuiltInPaneAdapter;

            void Attach(PanelContext &context) override {
                pane_.Attach(context.guiRenderer);
            }

            void Detach() override {
                pane_.Detach();
            }

            void Draw(const GlobalDockPaneDrawContext &context) override {
                DrawWorkspaceAssetBrowser(pane_, context);
            }

            void Reveal(const std::string_view absolutePath) {
                pane_.Reveal(absolutePath);
            }

        private:
            AssetBrowserPane pane_;
        };

        class ConsolePaneAdapter final : public BuiltInPaneAdapter {
        public:
            using BuiltInPaneAdapter::BuiltInPaneAdapter;

            void Attach(PanelContext &context) override {
                pane_.Attach(context.logQuery);
            }

            void Detach() override {
                pane_.Detach();
            }

            void Draw(const GlobalDockPaneDrawContext &context) override {
                GuiLive::Invoke<&GlobalDockConsolePane::Draw>(context.gui.theme.liveReload, pane_, context.contentOrigin,
                                                              context.contentWidth, context.gui);
            }

        private:
            GlobalDockConsolePane pane_;
        };

        class McpPaneAdapter final : public BuiltInPaneAdapter {
        public:
            McpPaneAdapter(GlobalDockTab tab, IWorkspaceMcpControls *controls) : BuiltInPaneAdapter(tab), controls_(controls) {}

            void Attach(PanelContext &context) override {
                pane_.Attach(context.logQuery, controls_);
            }

            void Detach() override {
                pane_.Detach();
            }

            void Draw(const GlobalDockPaneDrawContext &context) override {
                GuiLive::Invoke<&GlobalDockMcpPane::Draw>(context.gui.theme.liveReload, pane_, context.contentOrigin, context.contentWidth,
                                                          context.gui);
            }

            void FocusAudit(const WorkspaceMcpAuditReference &reference) {
                pane_.FocusAudit(reference);
            }

        private:
            GlobalDockMcpPane pane_;
            IWorkspaceMcpControls *controls_{};
        };

        class BuildOutputPaneAdapter final : public BuiltInPaneAdapter {
        public:
            using BuiltInPaneAdapter::BuiltInPaneAdapter;

            void Attach(PanelContext &context) override {
                pane_.Attach(context.buildOutputQuery);
                gameplayBuilds_ = context.gameplayBuilds;
                projectRoot_ = context.projectRoot;
            }

            void Detach() override {
                pane_.Detach();
                gameplayBuilds_ = nullptr;
                projectRoot_.clear();
            }

            void Draw(const GlobalDockPaneDrawContext &context) override {
                const auto activeBuild = gameplayBuilds_ != nullptr && !projectRoot_.empty()
                                             ? gameplayBuilds_->QueryActiveProject(projectRoot_)
                                             : std::nullopt;
                auto interaction = GuiLive::Invoke<&GlobalDockBuildOutputPane::Draw>(
                    context.gui.theme.liveReload, pane_, context.contentOrigin, context.contentWidth, context.gui, activeBuild);
                if (interaction.cancelBuild && gameplayBuilds_ != nullptr)
                    static_cast<void>(gameplayBuilds_->RequestCancel(*interaction.cancelBuild));
                ApplyBuildOutputNavigation(std::move(interaction.navigation), context.command);
            }

        private:
            GlobalDockBuildOutputPane pane_;
            const Application::GameplayBuildService *gameplayBuilds_{nullptr};
            std::string projectRoot_;
        };

        class OperationsPaneAdapter final : public BuiltInPaneAdapter {
        public:
            using BuiltInPaneAdapter::BuiltInPaneAdapter;

            void Attach(PanelContext &context) override {
                pane_.Attach(context.operationQuery, context.operationControl);
            }

            void Detach() override {
                pane_.Detach();
            }

            void Draw(const GlobalDockPaneDrawContext &context) override {
                GuiLive::Invoke<&GlobalDockOperationsPane::Draw>(context.gui.theme.liveReload, pane_, context.contentOrigin,
                                                                 context.contentWidth, context.gui);
            }

        private:
            GlobalDockOperationsPane pane_;
        };

        /** @brief Query only while the Physics pane is visible. Detach before the workspace owner retires. */
        class PhysicsPaneAdapter final : public BuiltInPaneAdapter {
        public:
            using BuiltInPaneAdapter::BuiltInPaneAdapter;

            void Attach(PanelContext &context) override {
                pane_.Attach(context.readPhysicsDebugger);
            }

            void Detach() override {
                pane_.Attach({});
            }

            void Draw(const GlobalDockPaneDrawContext &context) override {
                GuiLive::Invoke<&GlobalDockPhysicsPane::Draw>(context.gui.theme.liveReload, pane_, context.contentOrigin,
                                                              context.contentWidth, context.gui);
            }

        private:
            GlobalDockPhysicsPane pane_;
        };

        class NetworkPaneAdapter final : public BuiltInPaneAdapter {
        public:
            using BuiltInPaneAdapter::BuiltInPaneAdapter;

            void Attach(PanelContext &context) override {
                pane_.Attach(context.networkDebuggerQuery, context.networkDebuggerControl);
            }

            void Detach() override {
                pane_.Detach();
            }

            void Draw(const GlobalDockPaneDrawContext &context) override {
                GuiLive::Invoke<&GlobalDockNetworkPane::Draw>(context.gui.theme.liveReload, pane_, context.contentOrigin,
                                                              context.contentWidth, context.gui);
            }

        private:
            GlobalDockNetworkPane pane_;
        };
    }  // namespace

    /** @copydoc BuiltInGlobalDockPaneId */
    std::string_view BuiltInGlobalDockPaneId(const GlobalDockTab tab) noexcept {
        return PaneMetadata(tab).id;
    }

    /** @copydoc FocusGlobalDockMcpAudit */
    bool FocusGlobalDockMcpAudit(GlobalDockPanel &dock, const WorkspaceMcpAuditReference &reference) {
        if (!reference.operation || !reference.session.principal || !reference.session.session || !reference.session.generation)
            return false;
        const auto id = BuiltInGlobalDockPaneId(GlobalDockTab::Mcp);
        auto *pane = dynamic_cast<McpPaneAdapter *>(dock.FindPane(id));
        if (!pane || !dock.ActivatePane(id))
            return false;
        pane->FocusAudit(reference);
        return true;
    }

    /** @copydoc RevealGlobalDockAsset */
    bool RevealGlobalDockAsset(GlobalDockPanel &dock, const std::string_view absolutePath) {
        const auto id = BuiltInGlobalDockPaneId(GlobalDockTab::Assets);
        auto *pane = dynamic_cast<AssetPaneAdapter *>(dock.FindPane(id));
        if (!pane || !dock.ActivatePane(id))
            return false;
        pane->Reveal(absolutePath);
        return true;
    }

    /** @copydoc MakeDefaultGlobalDockPanel */
    GlobalDockPanel MakeDefaultGlobalDockPanel(const GlobalDockTab activeTab, IWorkspaceMcpControls *mcpControls) {
        using enum GlobalDockTab;
        GlobalDockPanel dock(BuiltInGlobalDockPaneId(activeTab));
        static_cast<void>(dock.RegisterPane(std::make_unique<AssetPaneAdapter>(Assets)));
        static_cast<void>(dock.RegisterPane(std::make_unique<ConsolePaneAdapter>(Console)));
        static_cast<void>(dock.RegisterPane(std::make_unique<BuildOutputPaneAdapter>(BuildOutput)));
        static_cast<void>(dock.RegisterPane(std::make_unique<OperationsPaneAdapter>(Operations)));
        static_cast<void>(dock.RegisterPane(std::make_unique<McpPaneAdapter>(Mcp, mcpControls)));
        static_cast<void>(dock.RegisterPane(std::make_unique<PaneAdapter<GlobalDockPerformancePane>>(Performance)));
        static_cast<void>(dock.RegisterPane(std::make_unique<PhysicsPaneAdapter>(Physics)));
        static_cast<void>(dock.RegisterPane(std::make_unique<PaneAdapter<GlobalDockAudioPane>>(Audio)));
        static_cast<void>(dock.RegisterPane(std::make_unique<NetworkPaneAdapter>(Network)));
        return dock;
    }

}  // namespace Horo::Editor
