include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/HoroDependencyDirection.cmake")

function(horo_editor_dock_targets output)
    set(${output}
        HoroEditorGlobalDockHostInternal HoroEditorGlobalDockChromeInternal HoroEditorGlobalDockBuildOutputInternal
        HoroEditorGlobalDockConsolePaneInternal HoroEditorGlobalDockMcpPaneInternal
        HoroEditorGlobalDockNetworkPaneInternal HoroEditorGlobalDockOperationsPaneInternal
        HoroEditorGlobalDockAudioPaneInternal HoroEditorGlobalDockPerformancePaneInternal HoroEditorGlobalDockPhysicsPaneInternal
        HoroEditorGlobalDockAssetLayoutInternal HoroEditorGlobalDockAssetCardsInternal HoroEditorContentBrowserProjectionInternal
        HoroEditorAiAssetPresentationInternal HoroEditorAssetBrowserInteractionInternal HoroEditorGlobalDockAssetViewInternal
        PARENT_SCOPE)
endfunction()

function(horo_verify_editor_dock_links root)
    horo_editor_dock_targets(panes)
    horo_verify_isolated_links("${root}"
        ${panes}
        HoroEditorDesignSystem HoroEditorUiDockLayout HoroEditorUiLayout HoroEditorUiTable HoroEditorTheme HoroEditorIcons
        HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroEditorLocalization
        HoroEditorGlobalDockContract HoroEditorGuiContext HoroEditorPresentationContracts
        HoroEditorWorkspacePanelContract HoroWorkspaceCommandContracts HoroEditorDataBus
        HoroGameplayBuildContracts HoroNetworkDebuggerApplication HoroNetworkApi HoroNetworkProjectPolicy HoroNetworkPreviewPreferences
        HoroAssetIdentity HoroAssetPreviewContract HoroInput HoroEditorSourceSnapshots
        HoroEditorAssetDropPolicyInternal HoroEditorDocumentRevisionInternal HoroSceneIdentity
        HoroInputPresentation HoroUiAccessibilityTypes HoroFoundation HoroFoundationJsonInternal
        HoroAI HoroAISceneModel HoroEditorAiAuthoringTypesInternal HoroEditorAiAuthoringWidgetsInternal
        HoroEditorBlackboardSnapshotTypes HoroEditorNumberParsingInternal HoroThirdPartyImGui nlohmann_json ${ARGN})
endfunction()

function(horo_configure_editor_dock_build)
    horo_editor_dock_targets(panes)
    foreach(target IN LISTS panes)
        horo_verify_editor_dock_links("${target}")
    endforeach()
    add_custom_target(HoroEditorDock DEPENDS ${panes})
endfunction()
