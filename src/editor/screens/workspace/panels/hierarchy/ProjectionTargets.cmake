add_library(HoroEditorHierarchyProjectionInternal STATIC
    editor/screens/workspace/panels/hierarchy/HierarchyEditSession.cpp
    editor/screens/workspace/panels/hierarchy/HierarchyEditIntents.cpp
    editor/screens/workspace/panels/hierarchy/prefab/HierarchyPrefabRows.cpp)
target_compile_features(HoroEditorHierarchyProjectionInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorHierarchyProjectionInternal
    PUBLIC HoroEngine::EditorHierarchyModel HoroEditorDocumentRevisionInternal HoroEditorPrefabHierarchy
        HoroEngine::SceneSourceModel HoroEngine::ScenePrimitiveCatalog
    PRIVATE HoroEditorSceneDocumentValidationInternal HoroEngine::InputPresentation)

set(_horo_hierarchy_projection_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-hierarchy-projection")
foreach(header IN ITEMS
    editor/screens/workspace/panels/hierarchy/HierarchyEditIntent.h
    editor/screens/workspace/panels/hierarchy/HierarchyEditSession.h
    editor/core/project_model/SceneObjectPresentation.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${_horo_hierarchy_projection_headers}/${header}")
endforeach()
target_include_directories(HoroEditorHierarchyProjectionInternal INTERFACE "${_horo_hierarchy_projection_headers}")
