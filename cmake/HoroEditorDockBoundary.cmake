include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/HoroDependencyDirection.cmake")

function(horo_editor_dock_targets output)
    set(${output}
        HoroEditorGlobalDockChromeInternal HoroEditorGlobalDockBuildOutputInternal
        HoroEditorGlobalDockConsolePaneInternal HoroEditorGlobalDockMcpPaneInternal
        HoroEditorGlobalDockNetworkPaneInternal HoroEditorGlobalDockOperationsPaneInternal
        HoroEditorGlobalDockAudioPaneInternal HoroEditorGlobalDockPerformancePaneInternal HoroEditorGlobalDockPhysicsPaneInternal
        HoroEditorGlobalDockAssetLayoutInternal HoroEditorContentBrowserProjectionInternal
        PARENT_SCOPE)
endfunction()

function(horo_verify_editor_dock_links root)
    horo_editor_dock_targets(panes)
    horo_verify_isolated_links("${root}"
        ${panes}
        HoroEditorDesignSystem HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroEditorLocalization
        HoroEditorPresentationContracts HoroEditorWorkspacePanelContract HoroWorkspaceCommandContracts HoroEditorDataBus
        HoroGameplayBuildContracts HoroNetworkDebuggerApplication HoroNetworkApi HoroAssetIdentity HoroAssetPreviewContract HoroInput
        HoroInputPresentation HoroUiAccessibilityTypes HoroFoundation HoroFoundationJsonInternal
        HoroThirdPartyImGui nlohmann_json ${ARGN})
endfunction()

function(horo_configure_editor_dock_build)
    horo_editor_dock_targets(panes)
    foreach(target IN LISTS panes)
        horo_verify_editor_dock_links("${target}")
    endforeach()
    add_custom_target(HoroEditorDock DEPENDS ${panes})
endfunction()
