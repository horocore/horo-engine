set(_horo_inspector_component_view "editor/screens/workspace/panels/inspector/component_fields")
add_library(HoroEditorInspectorComponentViewInternal STATIC
    "${_horo_inspector_component_view}/InspectorSceneWidgets.cpp"
    "${_horo_inspector_component_view}/InspectorAudioWidgets.cpp"
    "${_horo_inspector_component_view}/InspectorBehaviorCard.cpp"
    "${_horo_inspector_component_view}/InspectorCharacterWidgets.cpp")
target_compile_features(HoroEditorInspectorComponentViewInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorInspectorComponentViewInternal
    PUBLIC HoroEditorInspectorComponentEditTypesInternal HoroEngine::SceneComponentValues HoroEngine::PhysicsModel
        HoroEngine::GameplayAuthoringModel HoroEditorReplicationInspectorInternal
    PRIVATE HoroEditorInspectorFieldsInternal HoroEditorGuiContext HoroEngine::EditorDesignSystem
        HoroEngine::EditorLocalization HoroEditorGuiLiveApi HoroEngine::AssetIdentity)

set(_horo_inspector_component_view_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/inspector-component-view")
foreach(header IN ITEMS InspectorComponentWidgets.h InspectorBehaviorCard.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_inspector_component_view}/${header}"
        "${_horo_inspector_component_view_headers}/${_horo_inspector_component_view}/${header}")
endforeach()
target_include_directories(HoroEditorInspectorComponentViewInternal PUBLIC "$<BUILD_INTERFACE:${_horo_inspector_component_view_headers}>")
