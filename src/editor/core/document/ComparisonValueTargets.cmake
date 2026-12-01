add_library(HoroEditorSceneComparisonValuesInternal INTERFACE)
target_link_libraries(HoroEditorSceneComparisonValuesInternal INTERFACE HoroEngine::SceneIdentity)

set(_horo_scene_comparison_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-comparison-values")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/SceneObjectComparison.h"
    "${_horo_scene_comparison_headers}/editor/core/document/SceneObjectComparison.h")
target_include_directories(HoroEditorSceneComparisonValuesInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_scene_comparison_headers}>")
