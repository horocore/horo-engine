include(editor/core/project_model/ViewportCameraTargets.cmake)

add_library(HoroEditorScenePresentationValuesInternal INTERFACE)
target_link_libraries(HoroEditorScenePresentationValuesInternal INTERFACE
        HoroEditorViewportCameraInternal HoroEngine::SceneIdentity HoroEngine::SceneComponentValues)
set(_horo_scene_presentation_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-presentation")
file(REMOVE "${_horo_scene_presentation_headers}/editor/core/project_model/EditorViewportCamera.h")
foreach(header SceneLightValidation.h SceneObjectPreview.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/core/project_model/${header}"
        "${_horo_scene_presentation_headers}/editor/core/project_model/${header}")
endforeach()
target_include_directories(HoroEditorScenePresentationValuesInternal INTERFACE "$<BUILD_INTERFACE:${_horo_scene_presentation_headers}>")

include(editor/core/workspace/CommandContractTargets.cmake)
