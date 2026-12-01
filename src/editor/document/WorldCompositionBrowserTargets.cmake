add_library(HoroEditorWorldBrowserInternal STATIC editor/document/WorldCompositionBrowser.cpp)
target_compile_features(HoroEditorWorldBrowserInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorldBrowserInternal
    PUBLIC HoroEngine::EditorWorldDocumentTypes
    PRIVATE HoroEngine::WorldPartitionModel HoroEngine::FoundationCore)

set(_horo_world_browser_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-world-browser")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/WorldCompositionBrowser.h"
    "${_horo_world_browser_headers}/editor/document/WorldCompositionBrowser.h")
target_include_directories(HoroEditorWorldBrowserInternal INTERFACE "$<BUILD_INTERFACE:${_horo_world_browser_headers}>")

horo_verify_isolated_links(HoroEditorWorldBrowserInternal
    HoroEditorWorldDocumentTypes HoroWorldPartitionModel HoroFoundationCore HoroAssetIdentity)
