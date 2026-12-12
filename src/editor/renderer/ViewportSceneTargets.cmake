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

# Detached diagnostics consume existing viewport batches without adding Physics to ordinary viewport clients.
add_library(HoroEditorPhysicsDebugInternal STATIC
    editor/physics/debug/CharacterDebugTable.cpp
    editor/physics/debug/PhysicsDebugTable.cpp
    editor/physics/debug/CharacterDebugGeometry.cpp
    editor/physics/debug/PhysicsDebugSelection.cpp
    editor/physics/debug/PhysicsDebugGeometry.cpp)
target_compile_features(HoroEditorPhysicsDebugInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPhysicsDebugInternal PUBLIC HoroEngine::Physics HoroEngine::EditorViewportScene HoroEngine::PhysicsSceneIntegration HoroEngine::Runtime)
set(_horo_physics_debug_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-physics-debug")
foreach(header IN ITEMS PhysicsDebugGeometry.h CharacterDebugGeometry.h PhysicsDebugSelection.h
        PhysicsDebugPresentation.h PhysicsDebugTable.h CharacterDebugTable.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/physics/debug/${header}" "${_horo_physics_debug_headers}/${header}")
endforeach()
target_include_directories(HoroEditorPhysicsDebugInternal PUBLIC "$<BUILD_INTERFACE:${_horo_physics_debug_headers}>")
