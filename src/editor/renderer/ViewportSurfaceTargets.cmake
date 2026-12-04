include_guard(GLOBAL)

add_library(HoroEditorViewportSurfaceInternal INTERFACE)
target_compile_features(HoroEditorViewportSurfaceInternal INTERFACE cxx_std_20)
target_link_libraries(HoroEditorViewportSurfaceInternal
    INTERFACE HoroEngine::FoundationCore HoroEngine::RenderSurface HoroEngine::RenderLightTypes)

set(_horo_editor_viewport_surface_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-viewport-surface")
foreach(header IN ITEMS EditorViewportSurface.h EditorViewportTextureView.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_editor_viewport_surface_headers}/editor/renderer/${header}")
endforeach()
target_include_directories(HoroEditorViewportSurfaceInternal INTERFACE "$<BUILD_INTERFACE:${_horo_editor_viewport_surface_headers}>")
