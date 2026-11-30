add_library(HoroEditorContentBrowserProjectionInternal STATIC
    editor/screens/workspace/assets/browser/ContentBrowserProjection.cpp
    editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserBrowseState.cpp)
target_compile_features(HoroEditorContentBrowserProjectionInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorContentBrowserProjectionInternal PUBLIC HoroEngine::AssetPreviewContract)

set(_horo_content_projection_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-content-projection")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/ContentBrowserProjection.h"
    "${_horo_content_projection_headers}/editor/screens/workspace/assets/browser/ContentBrowserProjection.h")
set(_horo_asset_browse_header "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserBrowseState.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_asset_browse_header}"
    "${_horo_content_projection_headers}/${_horo_asset_browse_header}")
target_include_directories(HoroEditorContentBrowserProjectionInternal INTERFACE "${_horo_content_projection_headers}")
