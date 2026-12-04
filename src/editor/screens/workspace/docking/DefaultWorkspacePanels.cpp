#include "Horo/Editor/DefaultWorkspacePanels.h"

#include "Horo/Editor/WorkspacePanelRegistry.h"
#include "Horo/Editor/XRSimulatorPanel.h"
#include "DefaultWorkspacePanelFactories.h"
#include "editor/navigation/NavigationTab.h"
#include "editor/screens/workspace/panels/accessibility/AccessibilityContrastPanel.h"
#include "editor/screens/workspace/panels/game/GamePanel.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockBuiltInPanes.h"
#include "editor/screens/workspace/panels/global_dock/panes/platform/PlatformDiagnosticsPane.h"
#include "editor/screens/workspace/panels/input_mapping/InputMappingPanel.h"
#include "editor/screens/workspace/pcg/PCGGraphView.h"
#include "editor/screens/workspace/terrain/foliage/FoliagePaletteTab.h"

namespace Horo::Editor {
    /** @copydoc RegisterNavigationWorkspacePanel */
    void RegisterNavigationWorkspacePanel(WorkspacePanelRegistry &registry, NavigationBakeWorkspaceAccess access, EditorModalHost &modals) {
        registry.RegisterPanel(std::make_shared<NavigationTab>(std::move(access), modals));
    }

    /** @copydoc RegisterDefaultWorkspacePanels(WorkspacePanelRegistry&) */
    void RegisterDefaultWorkspacePanels(WorkspacePanelRegistry &registry) {
        RegisterDefaultWorkspacePanels(registry, {});
    }

    /** @copydoc RegisterDefaultWorkspacePanels(WorkspacePanelRegistry&,std::span<const GlobalDockPaneFactory>) */
    void RegisterDefaultWorkspacePanels(WorkspacePanelRegistry &registry,
                                        const std::span<const GlobalDockPaneFactory> globalDockPaneFactories) {
        RegisterDefaultWorkspacePanels(registry, globalDockPaneFactories, nullptr);
    }

    /** @copydoc RegisterDefaultWorkspacePanels(WorkspacePanelRegistry&,std::span<const GlobalDockPaneFactory>,IWorkspaceMcpControls*) */
    void RegisterDefaultWorkspacePanels(WorkspacePanelRegistry &registry,
                                        const std::span<const GlobalDockPaneFactory> globalDockPaneFactories,
                                        IWorkspaceMcpControls *mcpControls) {
        registry.RegisterPanel(CreateHierarchyPanel());
        registry.RegisterPanel(CreateInspectorPanel());
        registry.RegisterPanel(std::make_shared<InputMappingPanel>());
        registry.RegisterPanel(std::make_shared<AccessibilityContrastPanel>());
        registry.RegisterPanel(std::make_shared<FoliagePaletteTab>());
        auto globalDock = std::make_shared<GlobalDockPanel>(MakeDefaultGlobalDockPanel(GlobalDockTab::Assets, mcpControls));
        static_cast<void>(globalDock->RegisterPane(std::make_unique<PlatformDiagnosticsPane>()));
        for (const GlobalDockPaneFactory &factory : globalDockPaneFactories) {
            if (factory)
                static_cast<void>(globalDock->RegisterPane(factory()));
        }
        registry.RegisterPanel(std::move(globalDock));
        registry.RegisterPanel(CreateViewportPanel());
        registry.RegisterPanel(std::make_shared<GamePanel>());
        registry.RegisterPanel(std::make_shared<XRSimulatorPanel>());
        registry.RegisterPanel(CreateWorldCompositionPanel());
        registry.RegisterPanel(CreatePCGGraphWorkspacePanel());
    }
}  // namespace Horo::Editor
