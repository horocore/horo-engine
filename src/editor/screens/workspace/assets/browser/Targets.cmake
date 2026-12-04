include(editor/screens/workspace/assets/browser/ProjectionTargets.cmake)

add_library(HoroEditorContentBrowserModelInternal STATIC editor/screens/workspace/assets/browser/ContentBrowserModel.cpp)
target_compile_features(HoroEditorContentBrowserModelInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorContentBrowserModelInternal
    PUBLIC "$<LINK_ONLY:HoroEditorContentBrowserProjectionInternal>"
    PRIVATE HoroEngine::AssetImportMetadata HoroEngine::AssetRegistrySnapshot HoroEngine::Foundation nlohmann_json::nlohmann_json)

set(_horo_content_browser_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-content-browser")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/ContentBrowserModel.h"
    "${_horo_content_browser_headers}/editor/screens/workspace/assets/browser/ContentBrowserModel.h")
target_include_directories(HoroEditorContentBrowserModelInternal INTERFACE "${_horo_content_browser_headers}")
