include("${CMAKE_CURRENT_LIST_DIR}/ViewportCameraTargets.cmake")

add_library(HoroEditorScenePresentationValuesInternal INTERFACE)
target_link_libraries(HoroEditorScenePresentationValuesInternal INTERFACE
    HoroEditorViewportCameraInternal HoroEngine::SceneIdentity HoroEngine::SceneComponentValues)
set(_horo_scene_presentation_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-presentation")
file(REMOVE "${_horo_scene_presentation_headers}/editor/core/project_model/EditorViewportCamera.h")
foreach(header IN ITEMS EditorSceneObjectId.h SceneLightValidation.h SceneObjectLightPreview.h
        SceneObjectPreview.h SceneObjectTransformPreview.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_scene_presentation_headers}/editor/core/project_model/${header}")
endforeach()
target_include_directories(HoroEditorScenePresentationValuesInternal INTERFACE "$<BUILD_INTERFACE:${_horo_scene_presentation_headers}>")
