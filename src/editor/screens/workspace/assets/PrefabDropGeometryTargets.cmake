add_library(HoroEditorPrefabDropGeometryInternal STATIC editor/screens/workspace/assets/PrefabDropGeometry.cpp)
target_compile_features(HoroEditorPrefabDropGeometryInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPrefabDropGeometryInternal
    PUBLIC HoroEditorAssetViewportPlacementInternal
    PRIVATE HoroRuntimeSceneDefinition)
set(_horo_prefab_drop_geometry_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-prefab-drop-geometry")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/PrefabDropGeometry.h"
    "${_horo_prefab_drop_geometry_headers}/editor/screens/workspace/assets/PrefabDropGeometry.h")
target_include_directories(HoroEditorPrefabDropGeometryInternal
    PUBLIC "$<BUILD_INTERFACE:${_horo_prefab_drop_geometry_headers}>")
