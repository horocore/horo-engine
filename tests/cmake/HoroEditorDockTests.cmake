add_executable(HoroMcpAuditPaneTests unit/editor/McpAuditPaneTests.cpp)
target_include_directories(HoroMcpAuditPaneTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroMcpAuditPaneTests PRIVATE
    HoroEditorGlobalDockMcpPaneInternal HoroEditorPresentationContracts HoroEngine::EditorDesignSystem
    HoroEngine::EditorSettings HoroEngine::Foundation)
horo_register_catch_test(HoroMcpAuditPaneTests LABELS "unit;editor;mcp;headless")

add_executable(HoroGlobalDockNetworkPaneTests unit/editor/GlobalDockNetworkPaneTests.cpp)
target_include_directories(HoroGlobalDockNetworkPaneTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(HoroGlobalDockNetworkPaneTests PRIVATE
    HoroEditorGlobalDockNetworkPaneInternal HoroEditorGlobalDockChromeInternal HoroEditorPresentationContracts
    HoroEngine::EditorSettings HoroEngine::NetworkTransportNull)
horo_register_catch_test(HoroGlobalDockNetworkPaneTests LABELS "unit;editor;network;headless")

add_executable(HoroGlobalDockConsolePaneTests unit/editor/GlobalDockConsolePaneTests.cpp)
target_include_directories(HoroGlobalDockConsolePaneTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroGlobalDockConsolePaneTests PRIVATE
    HoroEditorGlobalDockConsolePaneInternal HoroEditorPresentationContracts HoroEngine::EditorDesignSystem
    HoroEngine::EditorSettings)
horo_register_catch_test(HoroGlobalDockConsolePaneTests LABELS "unit;editor;console;headless")

add_executable(HoroGlobalDockOperationsPaneTests unit/editor/GlobalDockOperationsPaneTests.cpp)
target_link_libraries(HoroGlobalDockOperationsPaneTests PRIVATE HoroEditorGlobalDockOperationsPaneInternal)
horo_register_catch_test(HoroGlobalDockOperationsPaneTests LABELS "unit;editor;operations;headless")

add_executable(HoroGlobalDockBuildOutputTests
        unit/editor/GlobalDockBuildOutputPaneTests.cpp
        unit/editor/GlobalDockBuildOutputToolbarRenderTests.cpp)
target_link_libraries(HoroGlobalDockBuildOutputTests PRIVATE
    HoroEditorGlobalDockBuildOutputInternal HoroEditorPresentationContracts HoroEngine::EditorSettings)
horo_register_catch_test(HoroGlobalDockBuildOutputTests LABELS "unit;editor;build-output;headless")

add_executable(HoroGlobalDockPreviewPaneTests unit/editor/GlobalDockPreviewPaneTests.cpp)
target_include_directories(HoroGlobalDockPreviewPaneTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroGlobalDockPreviewPaneTests PRIVATE
    HoroEditorGlobalDockAudioPaneInternal HoroEditorGlobalDockPerformancePaneInternal HoroEditorGlobalDockPhysicsPaneInternal
    HoroEditorPresentationContracts HoroEngine::EditorDesignSystem HoroEngine::EditorSettings)
horo_register_catch_test(HoroGlobalDockPreviewPaneTests LABELS "unit;editor;headless")

add_executable(HoroContentBrowserProjectionTests unit/editor/ContentBrowserProjectionTests.cpp)
target_link_libraries(HoroContentBrowserProjectionTests PRIVATE
    HoroEditorContentBrowserProjectionInternal HoroEditorGlobalDockAssetLayoutInternal)
horo_register_catch_test(HoroContentBrowserProjectionTests LABELS "unit;editor;assets;headless")

set(_horo_dock_checks
    HoroMcpAuditPaneTests HoroGlobalDockNetworkPaneTests HoroGlobalDockConsolePaneTests
    HoroGlobalDockOperationsPaneTests HoroGlobalDockBuildOutputTests HoroGlobalDockPreviewPaneTests HoroContentBrowserProjectionTests)
foreach(target IN LISTS _horo_dock_checks)
    horo_verify_editor_dock_links("${target}"
        Catch2 Catch2WithMain HoroNetworkTransportNull HoroEditorSettings HoroEditorSettingsStore
        HoroEditorInputActionsInternal HoroEditorServiceErrorsInternal HoroPlatformFileStorage HoroPlatformErrors
        HoroRootedStorageNativeInternal HoroRootedProjectOwnersInternal HoroRootedFileNativeInternal
        HoroPlatformProjectReadFiles HoroProjectReadFilesApi)
endforeach()
add_custom_target(HoroEditorDockChecks DEPENDS ${_horo_dock_checks})
