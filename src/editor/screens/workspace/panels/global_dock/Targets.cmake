include(HoroEditorDockBoundary)
include(editor/screens/workspace/ai/AssetPresentationTargets.cmake)
include(editor/screens/workspace/ai/AuthoringWidgetTargets.cmake)

set(_horo_global_dock_path editor/screens/workspace/panels/global_dock)

add_library(HoroEditorGlobalDockContract INTERFACE)
target_compile_features(HoroEditorGlobalDockContract INTERFACE cxx_std_20)
target_link_libraries(HoroEditorGlobalDockContract INTERFACE HoroEngine::EditorLocalization HoroThirdParty::ImGui)

add_library(HoroEditorGlobalDockHostInternal STATIC ${_horo_global_dock_path}/GlobalDockPanel.cpp)
target_compile_features(HoroEditorGlobalDockHostInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorGlobalDockHostInternal
    PUBLIC HoroEditorGlobalDockContract HoroEngine::EditorWorkspacePanelContract
    PRIVATE HoroEditorGuiContext HoroEngine::EditorUiDockLayout)

add_library(HoroEditorGlobalDockChromeInternal STATIC ${_horo_global_dock_path}/GlobalDockPaneChrome.cpp)
target_compile_features(HoroEditorGlobalDockChromeInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorGlobalDockChromeInternal PUBLIC HoroEngine::EditorDesignSystem)

add_library(HoroEditorGlobalDockAssetLayoutInternal STATIC ${_horo_global_dock_path}/panes/asset_browser/AssetBrowserPaneLayout.cpp)
target_compile_features(HoroEditorGlobalDockAssetLayoutInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorGlobalDockAssetLayoutInternal PUBLIC HoroEditorGlobalDockChromeInternal)

add_library(HoroEditorGlobalDockAssetCardsInternal STATIC ${_horo_global_dock_path}/panes/asset_browser/grid/AssetBrowserCards.cpp)
target_compile_features(HoroEditorGlobalDockAssetCardsInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorGlobalDockAssetCardsInternal
    PRIVATE HoroEditorContentBrowserProjectionInternal HoroEngine::EditorTheme HoroEngine::EditorIcons)

add_library(HoroEditorGlobalDockNetworkPaneInternal STATIC ${_horo_global_dock_path}/panes/network/GlobalDockNetworkPane.cpp)
target_compile_features(HoroEditorGlobalDockNetworkPaneInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorGlobalDockNetworkPaneInternal
    PUBLIC HoroEngine::NetworkDebuggerApplication HoroEngine::EditorLocalization HoroEngine::EditorUiTable
    PRIVATE HoroEngine::EditorDesignSystem HoroEditorGlobalDockChromeInternal HoroEditorGuiContext)

add_library(HoroEditorGlobalDockMcpPaneInternal STATIC ${_horo_global_dock_path}/panes/mcp/GlobalDockMcpPane.cpp)
target_compile_features(HoroEditorGlobalDockMcpPaneInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorGlobalDockMcpPaneInternal
    PUBLIC HoroEngine::WorkspaceCommandContracts HoroEngine::EditorLocalization
    PRIVATE HoroEditorGlobalDockChromeInternal HoroEditorGuiContext HoroEngine::Foundation)

add_library(HoroEditorGlobalDockBuildOutputInternal STATIC
    ${_horo_global_dock_path}/panes/build_output/GlobalDockBuildOutputPane.cpp
    ${_horo_global_dock_path}/panes/build_output/GlobalDockBuildOutputPaneToolbar.cpp)
target_compile_features(HoroEditorGlobalDockBuildOutputInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorGlobalDockBuildOutputInternal
    PUBLIC HoroEditorGlobalDockChromeInternal HoroEngine::EditorLocalization HoroEngine::Foundation HoroEngine::GameplayBuildContracts
    PRIVATE HoroEditorGuiContext)

add_library(HoroEditorGlobalDockConsolePaneInternal STATIC ${_horo_global_dock_path}/panes/console/GlobalDockConsolePane.cpp)
add_library(HoroEditorGlobalDockOperationsPaneInternal STATIC ${_horo_global_dock_path}/panes/operations/GlobalDockOperationsPane.cpp)
foreach(pane_target HoroEditorGlobalDockConsolePaneInternal HoroEditorGlobalDockOperationsPaneInternal)
    target_compile_features(${pane_target} PUBLIC cxx_std_20)
    target_link_libraries(${pane_target}
        PUBLIC HoroEngine::EditorLocalization HoroEngine::Foundation HoroThirdParty::ImGui
        PRIVATE HoroEditorGlobalDockChromeInternal HoroEditorGuiContext)
endforeach()

add_library(HoroEditorGlobalDockAudioPaneInternal STATIC ${_horo_global_dock_path}/panes/audio/GlobalDockAudioPane.cpp)
add_library(HoroEditorGlobalDockPerformancePaneInternal STATIC ${_horo_global_dock_path}/panes/performance/GlobalDockPerformancePane.cpp)
add_library(HoroEditorGlobalDockPhysicsPaneInternal STATIC ${_horo_global_dock_path}/panes/physics/GlobalDockPhysicsPane.cpp)
target_link_libraries(HoroEditorGlobalDockPhysicsPaneInternal PUBLIC HoroEngine::EditorUiTable)
set(_horo_physics_presentation "${CMAKE_CURRENT_BINARY_DIR}/internal/physics-presentation")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/physics/debug/PhysicsDebugPresentation.h"
    "${_horo_physics_presentation}/PhysicsDebugPresentation.h")
target_include_directories(HoroEditorGlobalDockPhysicsPaneInternal PUBLIC "$<BUILD_INTERFACE:${_horo_physics_presentation}>")
foreach(pane_target HoroEditorGlobalDockAudioPaneInternal HoroEditorGlobalDockPerformancePaneInternal HoroEditorGlobalDockPhysicsPaneInternal)
    target_compile_features(${pane_target} PUBLIC cxx_std_20)
    target_link_libraries(${pane_target}
        PUBLIC HoroEngine::EditorLocalization
        PRIVATE HoroEditorGlobalDockChromeInternal HoroEditorGuiContext)
endforeach()

set(_horo_dock_Chrome_headers
    ${_horo_global_dock_path}/GlobalDockPaneChrome.h
    ${_horo_global_dock_path}/GlobalDockPaneLayout.h)
set(_horo_dock_Host_headers ${_horo_global_dock_path}/GlobalDockPanel.h)
set(_horo_dock_NetworkPane_headers ${_horo_global_dock_path}/panes/network/GlobalDockNetworkPane.h)
set(_horo_dock_McpPane_headers ${_horo_global_dock_path}/panes/mcp/GlobalDockMcpPane.h)
set(_horo_dock_AssetLayout_headers ${_horo_global_dock_path}/panes/asset_browser/AssetBrowserPaneLayout.h)
set(_horo_dock_AssetCards_headers
    ${_horo_global_dock_path}/panes/asset_browser/grid/AssetBrowserCards.h
    editor/renderer/EditorUiTextures.h)
set(_horo_dock_ConsolePane_headers ${_horo_global_dock_path}/panes/console/GlobalDockConsolePane.h)
set(_horo_dock_OperationsPane_headers ${_horo_global_dock_path}/panes/operations/GlobalDockOperationsPane.h)
set(_horo_dock_AudioPane_headers ${_horo_global_dock_path}/panes/audio/GlobalDockAudioPane.h)
set(_horo_dock_PerformancePane_headers ${_horo_global_dock_path}/panes/performance/GlobalDockPerformancePane.h)
set(_horo_dock_PhysicsPane_headers ${_horo_global_dock_path}/panes/physics/GlobalDockPhysicsPane.h)
set(_horo_dock_BuildOutput_headers
    ${_horo_global_dock_path}/panes/build_output/GlobalDockBuildOutputPane.h
    editor/screens/workspace/docking/BuildDiagnosticNavigation.h)
foreach(pane IN ITEMS Host Chrome AssetLayout AssetCards NetworkPane McpPane BuildOutput ConsolePane OperationsPane AudioPane PerformancePane PhysicsPane)
    set(_horo_dock_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/global-dock-${pane}")
    foreach(header IN LISTS _horo_dock_${pane}_headers)
        horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${_horo_dock_headers}/${header}")
    endforeach()
    target_include_directories(HoroEditorGlobalDock${pane}Internal INTERFACE "${_horo_dock_headers}")
endforeach()
target_include_directories(HoroEditorGlobalDockAssetCardsInternal PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/internal/global-dock-AssetCards")

include("${CMAKE_CURRENT_LIST_DIR}/panes/asset_browser/Targets.cmake")
