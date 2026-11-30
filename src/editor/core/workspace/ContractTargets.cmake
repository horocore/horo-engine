add_library(HoroEditorScenePresentationValuesInternal STATIC editor/core/project_model/EditorViewportCamera.cpp)
target_compile_features(HoroEditorScenePresentationValuesInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorScenePresentationValuesInternal PUBLIC
        HoroEngine::SceneIdentity HoroEngine::SceneAuthoring)
set(_horo_scene_presentation_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-presentation")
foreach(header EditorViewportCamera.h SceneLightValidation.h SceneObjectPreview.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/core/project_model/${header}"
        "${_horo_scene_presentation_headers}/editor/core/project_model/${header}")
endforeach()
target_include_directories(HoroEditorScenePresentationValuesInternal PUBLIC "$<BUILD_INTERFACE:${_horo_scene_presentation_headers}>")

add_library(HoroWorkspaceCommandContracts STATIC editor/core/workspace/EditorSurfaceIdentity.cpp)
add_library(HoroEngine::WorkspaceCommandContracts ALIAS HoroWorkspaceCommandContracts)
target_compile_features(HoroWorkspaceCommandContracts PUBLIC cxx_std_20)
target_link_libraries(HoroWorkspaceCommandContracts PUBLIC HoroEngine::Foundation)
