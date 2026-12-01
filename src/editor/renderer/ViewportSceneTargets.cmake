add_library(HoroEditorViewportScene STATIC
    editor/renderer/EditorViewportScene.cpp
    editor/renderer/EditorViewportLightRevision.cpp
    editor/renderer/grid/EditorViewportGridGeometry.cpp
    editor/renderer/grid/ViewportOverlayTriangles.cpp
    editor/screens/workspace/panels/viewport/visualizers/light/LightVisualizerGeometry.cpp)
add_library(HoroEngine::EditorViewportScene ALIAS HoroEditorViewportScene)
target_compile_features(HoroEditorViewportScene PUBLIC cxx_std_20)
target_link_libraries(HoroEditorViewportScene PUBLIC
    HoroEngine::RenderSceneData HoroEngine::SceneIdentity HoroEditorViewportCameraInternal)

set(_horo_viewport_scene_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-viewport-scene")
foreach(header IN ITEMS editor/renderer/EditorViewportScene.h editor/renderer/EditorViewportPickingView.h
        editor/renderer/EditorViewportCrossFadeCapacity.h editor/renderer/grid/EditorViewportGridGeometry.h
        editor/renderer/grid/ViewportOverlayTriangles.h
        editor/screens/workspace/panels/viewport/visualizers/light/LightVisualizerGeometry.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${_horo_viewport_scene_headers}/${header}")
endforeach()
target_include_directories(HoroEditorViewportScene PUBLIC "$<BUILD_INTERFACE:${_horo_viewport_scene_headers}>")
