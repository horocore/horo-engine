set(_horo_browser_path editor/screens/workspace/panels/global_dock/panes/asset_browser)

add_library(HoroEditorAssetBrowserInteractionInternal STATIC ${_horo_browser_path}/grid/AssetBrowserInteractionSession.cpp)
target_compile_features(HoroEditorAssetBrowserInteractionInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorAssetBrowserInteractionInternal PUBLIC
    HoroEngine::AI HoroEngine::AssetIdentity HoroEngine::EditorSourceSnapshots HoroEditorContentBrowserProjectionInternal
    HoroEditorAiAuthoringTypesInternal)

set(_horo_browser_interaction_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/asset-browser-interaction")
foreach(header IN ITEMS
        ${_horo_browser_path}/AssetBrowserCommand.h
        ${_horo_browser_path}/grid/AssetBrowserInteractionSession.h
        editor/screens/workspace/ai/AiAssetCreationRequests.h
        editor/screens/workspace/ai/queries/EnvironmentQueryCreationRequest.h
        editor/screens/workspace/assets/browser/ContentBrowserTransfer.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${_horo_browser_interaction_headers}/${header}")
endforeach()
target_include_directories(HoroEditorAssetBrowserInteractionInternal PUBLIC
    "$<BUILD_INTERFACE:${_horo_browser_interaction_headers}>")

add_library(HoroEditorGlobalDockAssetViewInternal STATIC
    ${_horo_browser_path}/AssetBrowserPane.cpp
    ${_horo_browser_path}/AssetBrowserToolbar.cpp
    ${_horo_browser_path}/commands/AssetBrowserActions.cpp
    ${_horo_browser_path}/commands/AssetBrowserDialogs.cpp
    ${_horo_browser_path}/grid/AssetBrowserGrid.cpp)
target_compile_features(HoroEditorGlobalDockAssetViewInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorGlobalDockAssetViewInternal
    PUBLIC HoroEditorAssetBrowserInteractionInternal HoroEditorGlobalDockAssetCardsInternal
        HoroEngine::AssetIdentity HoroEngine::EditorLocalization
    PRIVATE HoroEditorAiAssetPresentationInternal HoroEditorAiAuthoringWidgetsInternal HoroEditorAssetDropPolicyInternal
        HoroEditorGlobalDockAssetLayoutInternal HoroEditorGuiContext HoroEngine::EditorDesignSystem
        HoroEngine::AssetPreviewContract)

set(_horo_browser_view_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/asset-browser-view")
foreach(header IN ITEMS
        ${_horo_browser_path}/AssetBrowserLabels.h
        ${_horo_browser_path}/AssetBrowserPane.h
        ${_horo_browser_path}/AssetBrowserToolbar.h
        ${_horo_browser_path}/AssetBrowserView.h
        ${_horo_browser_path}/commands/AssetBrowserActions.h
        ${_horo_browser_path}/commands/AssetBrowserDialogs.h
        ${_horo_browser_path}/grid/AssetBrowserGrid.h
        editor/screens/workspace/ai/RecentAiAsset.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${_horo_browser_view_headers}/${header}")
endforeach()
target_include_directories(HoroEditorGlobalDockAssetViewInternal PUBLIC "$<BUILD_INTERFACE:${_horo_browser_view_headers}>")
