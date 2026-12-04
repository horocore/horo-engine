add_library(HoroEditorNavigationBakeHostInternal STATIC EXCLUDE_FROM_ALL EditorNavigationBakeHost.cpp)
target_compile_features(HoroEditorNavigationBakeHostInternal PUBLIC cxx_std_20)

set(navigation_headers "${CMAKE_CURRENT_BINARY_DIR}/include")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/EditorNavigationBakeHost.h"
    "${navigation_headers}/EditorNavigationBakeHost.h")
target_include_directories(HoroEditorNavigationBakeHostInternal PUBLIC "$<BUILD_INTERFACE:${navigation_headers}>")
target_link_libraries(HoroEditorNavigationBakeHostInternal
    PUBLIC HoroEngine::EditorNavigationBakeWorkspace
    PRIVATE HoroEngine::EditorNavigationViewport HoroNativeNavigationBakeHost HoroEngine::NavigationBakeAutomation
        HoroEngine::PlatformProjectIo)
