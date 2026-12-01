add_library(HoroEditorHierarchyPresentationInternal STATIC
    editor/screens/workspace/panels/hierarchy/HierarchyPanelView.cpp
    editor/screens/workspace/panels/hierarchy/prefab/HierarchyPrefabContext.cpp
    editor/screens/workspace/panels/hierarchy/prefab/HierarchyPrefabDragDrop.cpp)
target_compile_features(HoroEditorHierarchyPresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorHierarchyPresentationInternal
    PUBLIC HoroEditorHierarchyProjectionInternal HoroEditorAssetDropPolicyInternal HoroEngine::Input HoroEngine::EditorLocalization
    PRIVATE HoroEditorGuiContext HoroEngine::EditorMenuModel HoroEngine::EditorDesignSystem HoroEngine::EditorTheme
        HoroEngine::EditorIcons HoroThirdParty::ImGui)

set(_horo_hierarchy_view_header editor/screens/workspace/panels/hierarchy/HierarchyPanelView.h)
set(_horo_hierarchy_view_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-hierarchy-view")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_hierarchy_view_header}"
    "${_horo_hierarchy_view_headers}/${_horo_hierarchy_view_header}")
target_include_directories(HoroEditorHierarchyPresentationInternal PUBLIC "$<BUILD_INTERFACE:${_horo_hierarchy_view_headers}>")
