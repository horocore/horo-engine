set(_horo_inspector_edit_session "editor/screens/workspace/panels/inspector/edits")
add_library(HoroEditorInspectorComponentEditTypesInternal INTERFACE)
set(_horo_inspector_component_edit_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/inspector-component-edit-types")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_inspector_edit_session}/InspectorComponentEdit.h"
    "${_horo_inspector_component_edit_headers}/${_horo_inspector_edit_session}/InspectorComponentEdit.h")
target_include_directories(HoroEditorInspectorComponentEditTypesInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_inspector_component_edit_headers}>")

add_library(HoroEditorInspectorEditSessionInternal STATIC
    "${_horo_inspector_edit_session}/InspectorEditSession.cpp"
    "${_horo_inspector_edit_session}/InspectorAudioEditSession.cpp"
    "${_horo_inspector_edit_session}/InspectorCharacterEditSession.cpp")
target_compile_features(HoroEditorInspectorEditSessionInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorInspectorEditSessionInternal
    PUBLIC HoroEditorInspectorComponentEditTypesInternal HoroEditorDocumentRevisionInternal HoroEngine::SceneSourceModel
    PRIVATE HoroEditorSceneDocumentValidationInternal HoroEngine::PhysicsModel)

set(_horo_inspector_edit_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/inspector-edit-session")
foreach(header IN ITEMS
        editor/core/document/SceneObjectTransformUpdate.h
        editor/core/project_model/SceneObjectPresentation.h
        "${_horo_inspector_edit_session}/InspectorEditAction.h"
        "${_horo_inspector_edit_session}/InspectorEditSession.h")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${_horo_inspector_edit_headers}/${header}")
endforeach()
horo_forward_build_header(
    "${CMAKE_CURRENT_SOURCE_DIR}/editor/core/project_model/SceneLightValidation.h"
    "${_horo_inspector_edit_headers}-private/editor/core/project_model/SceneLightValidation.h")
target_include_directories(HoroEditorInspectorEditSessionInternal
    PUBLIC "$<BUILD_INTERFACE:${_horo_inspector_edit_headers}>"
    PRIVATE "${_horo_inspector_edit_headers}-private")
