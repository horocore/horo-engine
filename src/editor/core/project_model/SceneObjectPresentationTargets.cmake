add_library(HoroEditorSceneObjectPresentationInternal INTERFACE)
target_compile_features(HoroEditorSceneObjectPresentationInternal INTERFACE cxx_std_20)
target_link_libraries(HoroEditorSceneObjectPresentationInternal INTERFACE
    HoroEngine::FoundationCore HoroEngine::GameplayAuthoringModel HoroEngine::PhysicsModel
    HoroEngine::SceneAuthoring HoroEngine::SceneComponentValues HoroEngine::SceneIdentity)

set(_horo_scene_object_presentation_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-object-presentation")
set(_horo_scene_object_presentation_header "editor/core/project_model/SceneObjectPresentation.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_scene_object_presentation_header}"
    "${_horo_scene_object_presentation_headers}/${_horo_scene_object_presentation_header}")
target_include_directories(HoroEditorSceneObjectPresentationInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_scene_object_presentation_headers}>")
