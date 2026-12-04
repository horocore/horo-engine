add_library(HoroEditorPrefabHierarchy STATIC
    editor/core/prefab/hierarchy/PrefabHierarchyProjection.cpp
    editor/core/prefab/hierarchy/PrefabHierarchyCommand.cpp)
target_compile_features(HoroEditorPrefabHierarchy PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPrefabHierarchy PUBLIC HoroEngine::ScenePrefabProjectionModel)

set(_horo_editor_prefab_hierarchy_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-prefab-hierarchy")
foreach(header PrefabHierarchyProjection.h PrefabHierarchyCommand.h PrefabHierarchyTarget.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_editor_prefab_hierarchy_headers}/editor/core/prefab/hierarchy/${header}")
endforeach()
target_include_directories(HoroEditorPrefabHierarchy INTERFACE "${_horo_editor_prefab_hierarchy_headers}")
