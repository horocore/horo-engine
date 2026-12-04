add_library(HoroEditorViewportLightMarkersInternal STATIC
    editor/screens/workspace/panels/viewport/visualizers/light/LightMarkerLayer.cpp)
target_compile_features(HoroEditorViewportLightMarkersInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorViewportLightMarkersInternal
    PUBLIC HoroEngine::FoundationCore HoroEngine::SceneIdentity HoroEngine::RenderLightTypes HoroThirdParty::ImGui
    PRIVATE HoroEditorViewportProjectionInternal HoroEngine::EditorIcons HoroEngine::EditorTheme)

set(_horo_light_marker_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-viewport-light-markers")
foreach(header LightMarkerLayer.h ViewportLightPresentation.h)
    set(path "editor/screens/workspace/panels/viewport/visualizers/light/${header}")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${path}" "${_horo_light_marker_headers}/${path}")
endforeach()
target_include_directories(HoroEditorViewportLightMarkersInternal INTERFACE "${_horo_light_marker_headers}")
