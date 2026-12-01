add_library(HoroEditorSceneConflictCompareModalInternal STATIC
    editor/modals/scene_compare/SceneConflictCompareModal.cpp)
target_compile_features(HoroEditorSceneConflictCompareModalInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSceneConflictCompareModalInternal
    PUBLIC HoroEngine::EditorModalHost HoroEditorSceneComparisonValuesInternal
    PRIVATE HoroEditorGuiContext HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization HoroEngine::Foundation)

set(_horo_scene_conflict_compare_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-conflict-compare")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/SceneConflictCompareModalFactory.h"
    "${_horo_scene_conflict_compare_headers}/editor/modals/scene_compare/SceneConflictCompareModalFactory.h")
target_include_directories(HoroEditorSceneConflictCompareModalInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_scene_conflict_compare_headers}>")
