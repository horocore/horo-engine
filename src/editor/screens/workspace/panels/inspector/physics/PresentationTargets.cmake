include(HoroDependencyDirection)

set(_physics_inspector "editor/screens/workspace/panels/inspector/physics")
add_library(HoroEditorPhysicsInspectorPresentationInternal STATIC
    "${_physics_inspector}/InspectorPanelPhysicsBody.cpp"
    "${_physics_inspector}/InspectorPanelPhysicsCollider.cpp"
    "${_physics_inspector}/InspectorPanelPhysicsConstraint.cpp"
    "${_physics_inspector}/editing/PhysicsInspectorDraft.cpp"
    "${_physics_inspector}/editing/PhysicsInspectorFrame.cpp"
    "${_physics_inspector}/editing/PhysicsInspectorWidgets.cpp")
target_compile_features(HoroEditorPhysicsInspectorPresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPhysicsInspectorPresentationInternal
    PUBLIC HoroEditorGuiContext HoroEngine::PhysicsModel
    PRIVATE HoroEditorInspectorPhysicsFieldsInternal HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization)

set(_physics_inspector_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/physics-inspector-presentation")
foreach(header IN ITEMS editor/core/workspace/PhysicsInspectorChoices.h
        "${_physics_inspector}/editing/PhysicsInspectorDraft.h"
        "${_physics_inspector}/editing/PhysicsInspectorFrame.h"
        "${_physics_inspector}/editing/PhysicsInspectorWidgets.h")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${_physics_inspector_headers}/${header}")
endforeach()
target_include_directories(HoroEditorPhysicsInspectorPresentationInternal PUBLIC
    "$<BUILD_INTERFACE:${_physics_inspector_headers}>")

horo_verify_isolated_links(HoroEditorPhysicsInspectorPresentationInternal
    HoroEditorInspectorPhysicsFieldsInternal HoroEditorGuiContext HoroPhysicsModel HoroPhysicsDiagnostics HoroSceneIdentity
    HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme HoroEditorIcons HoroEditorLocalization HoroEditorGuiLiveApi
    HoroEditorControlMetadataInternal HoroUiAccessibilityTypes HoroInputPresentation HoroThirdPartyImGui
    HoroAssetIdentity HoroFoundation HoroFoundationJsonInternal nlohmann_json)
