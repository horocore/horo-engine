add_library(HoroEditorPrefabSourceCapture STATIC
    editor/screens/workspace/prefab/hierarchy/PrefabHierarchySources.cpp)
target_compile_features(HoroEditorPrefabSourceCapture PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPrefabSourceCapture PUBLIC
    HoroEngine::AssetCore HoroEngine::PrefabAuthoring HoroEngine::ProjectMutationGuard)

set(_horo_prefab_source_capture_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-prefab-source-capture")
foreach(header PrefabHierarchySourceCapture.h PrefabHierarchySources.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_prefab_source_capture_headers}/editor/screens/workspace/prefab/hierarchy/${header}")
endforeach()
target_include_directories(HoroEditorPrefabSourceCapture INTERFACE "${_horo_prefab_source_capture_headers}")
