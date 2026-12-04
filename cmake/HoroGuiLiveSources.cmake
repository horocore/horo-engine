# Register drawing here; common host call sites dispatch without guards in GUI bodies.
# Headers/state layouts remain host ABI: rebuild the editor after changing them.
horo_editor_dock_targets(horo_dock_live_owners)
set(horo_gui_live_owners HoroGui HoroEditorDesignSystem HoroEditorFormRowsInternal HoroEditorUiLayout HoroEditorUiDockLayout HoroEditorUiTable
    HoroGuiScreenHost HoroEditorStartupScreens HoroEditorAssetImportModal
    HoroEditorTerrainBrushesInternal HoroEditorTerrainViewportGeometryInternal HoroEditorTerrainViewportToolInternal
    HoroEditorSequenceTimeline HoroEditorSnackbar
    HoroEditorStatusBarInternal HoroEditorHierarchyProjectionInternal HoroEditorViewportLightMarkersInternal HoroEditorStartupViewsInternal
    HoroEditorHierarchyPresentationInternal HoroEditorInspectorEditSessionInternal HoroEditorGameInspectionInternal HoroEditorGamePanelPresentationInternal
    HoroEditorProjectCreationViewInternal HoroEditorAiAuthoringWidgetsInternal
    HoroEditorSettingsPresentationInternal HoroEditorWorldCompositionPresentationInternal HoroEditorSourceDocumentViewInternal
    HoroEditorUiCanvasPresentationInternal HoroEditorViewportInteractionInternal HoroEditorViewportPresentationInternal
    HoroEditorViewportPlayCaptionsInternal HoroEditorAccessibilityContrastViewInternal HoroEditorWorkspaceToolbarInternal
    HoroEditorNavigationOverlayInternal HoroEditorNavigationBakePresentationInternal
    HoroEditorDecisionAuthoringViewInternal HoroEditorBlackboardPresentationInternal
    HoroEditorEnvironmentQueryAuthoringInternal HoroEditorSequenceDocumentViewInternal
    HoroEditorInputMappingPresentationInternal
    HoroEditorInspectorComponentViewInternal HoroEditorNavigationInspectorPresentationInternal
    HoroEditorInspectorContributionViewInternal HoroEditorExtensionFormResourcesInternal
    HoroEditorGameplayBehaviorModalInternal HoroEditorBuildReleasePresentationInternal HoroEditorWorldLayerPresentationInternal
    HoroEditorPlayTopologyModalInternal HoroEditorSourceDocumentCloseModalInternal HoroEditorPrefabCreationModalInternal
    HoroEditorPackageModalInternal
    HoroEditorSaveLoadManagerModalInternal HoroEditorSceneConflictCompareModalInternal HoroEditorPCGPreviewPresentationInternal
    HoroEditorPhysicsInspectorPresentationInternal HoroEditorNavigationInspectorSessionInternal ${horo_dock_live_owners})
set_property(TARGET HoroGui PROPERTY HORO_GUI_LIVE_SOURCE_OWNERS "${horo_gui_live_owners}")
set(horo_gui_owned_sources "")
foreach(owner IN LISTS horo_gui_live_owners)
    get_target_property(owned_sources ${owner} SOURCES)
    foreach(source IN LISTS owned_sources)
        if(IS_ABSOLUTE "${source}")
            file(RELATIVE_PATH source "${PROJECT_SOURCE_DIR}/src" "${source}")
        endif()
        list(APPEND horo_gui_owned_sources "${source}")
    endforeach()
endforeach()
set(horo_workspace_live_view_sources
    editor/screens/workspace/EditorWorkspaceView.cpp
    editor/screens/workspace/toolbar/WorkspaceToolbar.cpp
    editor/screens/workspace/ai/blackboard/BlackboardKeyWidgets.cpp
    editor/screens/workspace/ai/blackboard/BlackboardDocumentView.cpp
    editor/screens/workspace/ai/blackboard/EditorWorkspaceViewBlackboard.cpp
    editor/screens/workspace/ai/decisions/graph/EditorWorkspaceViewDecisionGraph.cpp
    editor/screens/workspace/ai/decisions/panels/DecisionTaskPalette.cpp
    editor/screens/workspace/ai/decisions/panels/BehaviorTreeAuthoringView.cpp
    editor/screens/workspace/ai/decisions/panels/DecisionTaskPropertyEditor.cpp
    editor/screens/workspace/ai/decisions/panels/DecisionTaskPropertiesView.cpp
    editor/screens/workspace/ai/queries/EnvironmentQueryAuthoringView.cpp
    editor/screens/workspace/ai/queries/EnvironmentQueryGameplayTestView.cpp
    editor/screens/workspace/extensions/ExtensionRecoveryView.cpp
    editor/screens/workspace/extensions/activity/ExtensionActivityPlot.cpp
    editor/screens/workspace/extensions/activity/ExtensionActivityView.cpp
    editor/screens/workspace/pcg/EditorWorkspaceViewPCG.cpp
    editor/screens/workspace/pcg/preview/PCGPreviewView.cpp
    editor/screens/workspace/prefab/workspace/EditorWorkspaceViewPrefabDocument.cpp
    editor/screens/workspace/sequence/EditorWorkspaceViewSequence.cpp
    editor/screens/workspace/sequence/SequenceDocumentView.cpp
    editor/screens/workspace/source/EditorWorkspaceViewSource.cpp
    editor/screens/workspace/source/SourceDocumentView.cpp
    editor/screens/workspace/terrain/workspace/EditorWorkspaceViewTerrain.cpp
    editor/screens/workspace/ui_canvas/EditorWorkspaceViewUiCanvas.cpp
    editor/screens/workspace/ui_canvas/UiCanvasDocumentView.cpp
    editor/screens/workspace/world/WorldLayerOutliner.cpp)
set(HORO_GUI_LIVE_SHARED_SOURCES "")
foreach(source IN LISTS horo_gui_owned_sources)
    # Presentation families share one compiled component implementation. Screen controllers,
    # theme/font ownership and native source-widget backends remain in the host.
    if(source IN_LIST horo_workspace_live_view_sources OR
            source MATCHES "^editor/(design_system/|widgets/controls/|status_bar/|modals/|navigation/|pcg/|screens/workspace/panels/|source_editor/SourceEditorTools\\.cpp)")
        list(APPEND HORO_GUI_LIVE_SHARED_SOURCES "${PROJECT_SOURCE_DIR}/src/${source}")
    endif()
endforeach()

horo_register_live_gui(Shell editor/screens/GuiScreenHost.cpp Horo::Editor::GuiScreenHost::Draw MEMBER HEADER include/Horo/Editor/GuiScreenHost.h)
horo_register_live_gui(Snackbar editor/design_system/components/EditorSnackbarHost.cpp Horo::Editor::EditorSnackbarHost::Draw MEMBER HEADER include/Horo/Editor/EditorSnackbarHost.h)
horo_register_live_gui(Navigation editor/navigation/NavigationTab.cpp Horo::Editor::NavigationTab::DrawPanel MEMBER BASE Horo::Editor::IWorkspacePanel)
horo_register_live_gui(WorldComposition editor/screens/workspace/panels/world_composition/WorldCompositionTab.cpp Horo::Editor::WorldCompositionTab::DrawPanel MEMBER BASE Horo::Editor::IWorkspacePanel)
horo_register_live_gui(NavigationBakeCancel editor/navigation/NavigationBakeCancelModal.cpp Horo::Editor::NavigationBakeCancelModal::Draw MEMBER BASE Horo::Editor::EditorModal)

horo_register_live_gui(Welcome editor/screens/welcome/WelcomeView.cpp Horo::Editor::DrawWelcomeView)
horo_register_live_gui(ProjectCreation editor/screens/project_creation/ProjectCreationView.cpp Horo::Editor::DrawProjectCreationView)
horo_register_live_gui(ProjectLoading editor/screens/project_loading/ProjectLoadingView.cpp Horo::Editor::DrawProjectLoadingView)
horo_register_live_gui(Settings editor/modals/settings/SettingsModal.cpp Horo::Editor::SettingsModal::Draw MEMBER BASE Horo::Editor::EditorModal HEADER include/Horo/Editor/SettingsModal.h)
horo_register_live_gui(Workspace editor/screens/workspace/EditorWorkspaceView.cpp Horo::Editor::EditorWorkspaceView::Draw MEMBER)
horo_register_live_gui(Inspector editor/screens/workspace/panels/inspector/InspectorPanel.cpp Horo::Editor::InspectorPanel::DrawPanel MEMBER BASE Horo::Editor::IWorkspacePanel)
horo_register_live_gui(Hierarchy editor/screens/workspace/panels/hierarchy/HierarchyPanel.cpp Horo::Editor::HierarchyPanel::DrawPanel MEMBER BASE Horo::Editor::IWorkspacePanel)
horo_register_live_gui(Viewport editor/screens/workspace/panels/viewport/ViewportPanel.cpp Horo::Editor::ViewportPanel::DrawPanel MEMBER BASE Horo::Editor::IWorkspacePanel)
horo_register_live_gui(Game editor/screens/workspace/panels/game/GamePanel.cpp Horo::Editor::GamePanel::DrawPanel MEMBER BASE Horo::Editor::IWorkspacePanel)
horo_register_live_gui(GlobalDock editor/screens/workspace/panels/global_dock/GlobalDockPanel.cpp Horo::Editor::GlobalDockPanel::DrawPanel MEMBER BASE Horo::Editor::IWorkspacePanel)
horo_register_live_gui(InputMapping editor/screens/workspace/panels/input_mapping/InputMappingPanel.cpp Horo::Editor::InputMappingPanel::DrawPanel MEMBER BASE Horo::Editor::IWorkspacePanel)

# Built-in modal and embedded-pane presentation groups.
horo_register_live_gui(BuildReleaseModal editor/modals/build_release/BuildReleaseModal.cpp Horo::Editor::BuildReleaseModal::Draw MEMBER BASE Horo::Editor::EditorModal)
horo_register_live_gui(BuildModal editor/modals/build_release/BuildModal.cpp Horo::Editor::BuildModal::Draw MEMBER BASE Horo::Editor::EditorModal)
horo_register_live_gui(AssetImportModal editor/modals/asset_import/AssetImportModal.cpp Horo::Editor::AssetImportModal::Draw MEMBER BASE Horo::Editor::EditorModal)
horo_register_live_gui(EditorPageModal editor/modals/extension_pages/EditorPageModal.cpp Horo::Editor::EditorPageModal::Draw MEMBER BASE Horo::Editor::EditorModal)
horo_register_live_gui(GameplayBehaviorFilenameModal editor/modals/gameplay_behavior/GameplayBehaviorFilenameModal.cpp Horo::Editor::GameplayBehaviorFilenameModal::Draw MEMBER BASE Horo::Editor::EditorModal)
horo_register_live_gui(PackageModal editor/modals/packages/PackageModal.cpp Horo::Editor::PackageModal::Draw MEMBER BASE Horo::Editor::EditorModal)
horo_register_live_gui(PlayTopologyModal editor/modals/play_topology/PlayTopologyModal.cpp Horo::Editor::PlayTopologyModal::Draw MEMBER BASE Horo::Editor::EditorModal)
horo_register_live_gui(PrefabCreationModal editor/modals/prefab_creation/PrefabCreationModal.cpp Horo::Editor::PrefabCreationModal::Draw MEMBER BASE Horo::Editor::EditorModal)
horo_register_live_gui(SceneConflictCompareModal editor/modals/scene_compare/SceneConflictCompareModal.cpp Horo::Editor::SceneConflictCompareModal::Draw MEMBER BASE Horo::Editor::EditorModal)
horo_register_live_gui(SourceDocumentCloseModal editor/modals/source_document/SourceDocumentCloseModal.cpp Horo::Editor::SourceDocumentCloseModal::Draw MEMBER BASE Horo::Editor::EditorModal)
horo_register_live_gui(CreateWorldLayerModal editor/modals/world_layer/CreateWorldLayerModal.cpp Horo::Editor::CreateWorldLayerModal::Draw MEMBER BASE Horo::Editor::EditorModal)
horo_register_live_gui(AssetBrowserPane editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserPane.cpp Horo::Editor::AssetBrowserPane::Draw MEMBER)
horo_register_live_gui(GlobalDockAudioPane editor/screens/workspace/panels/global_dock/panes/audio/GlobalDockAudioPane.cpp Horo::Editor::GlobalDockAudioPane::Draw MEMBER)
horo_register_live_gui(GlobalDockBuildOutputPane editor/screens/workspace/panels/global_dock/panes/build_output/GlobalDockBuildOutputPane.cpp Horo::Editor::GlobalDockBuildOutputPane::Draw MEMBER)
horo_register_live_gui(GlobalDockConsolePane editor/screens/workspace/panels/global_dock/panes/console/GlobalDockConsolePane.cpp Horo::Editor::GlobalDockConsolePane::Draw MEMBER)
horo_register_live_gui(GlobalDockMcpPane editor/screens/workspace/panels/global_dock/panes/mcp/GlobalDockMcpPane.cpp Horo::Editor::GlobalDockMcpPane::Draw MEMBER)
horo_register_live_gui(GlobalDockNetworkPane editor/screens/workspace/panels/global_dock/panes/network/GlobalDockNetworkPane.cpp Horo::Editor::GlobalDockNetworkPane::Draw MEMBER)
horo_register_live_gui(GlobalDockOperationsPane editor/screens/workspace/panels/global_dock/panes/operations/GlobalDockOperationsPane.cpp Horo::Editor::GlobalDockOperationsPane::Draw MEMBER)
horo_register_live_gui(GlobalDockPerformancePane editor/screens/workspace/panels/global_dock/panes/performance/GlobalDockPerformancePane.cpp Horo::Editor::GlobalDockPerformancePane::Draw MEMBER)
horo_register_live_gui(GlobalDockPhysicsPane editor/screens/workspace/panels/global_dock/panes/physics/GlobalDockPhysicsPane.cpp Horo::Editor::GlobalDockPhysicsPane::Draw MEMBER)
