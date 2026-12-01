set(_navigation_inspector "editor/screens/workspace/panels/inspector/navigation")
add_library(HoroEditorNavigationInspectorSessionInternal STATIC
    "${_navigation_inspector}/NavigationInspectorSession.cpp")
target_compile_features(HoroEditorNavigationInspectorSessionInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorNavigationInspectorSessionInternal
    PUBLIC HoroEditorPrefabHierarchy HoroEngine::EditorNavigationEditPreparation HoroEngine::SceneSourceModel
    PRIVATE HoroEngine::PrefabComponentProjection)

set(_navigation_inspector_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/navigation-inspector-session")
foreach(header IN ITEMS editor/core/workspace/NavigationInspectorRequest.h
        editor/core/project_model/SceneObjectPresentation.h "${_navigation_inspector}/NavigationInspectorSession.h")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${_navigation_inspector_headers}/${header}")
endforeach()
target_include_directories(HoroEditorNavigationInspectorSessionInternal PUBLIC
    "$<BUILD_INTERFACE:${_navigation_inspector_headers}>")
