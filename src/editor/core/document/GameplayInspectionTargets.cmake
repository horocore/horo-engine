add_library(HoroEditorSceneGameplayInspectionInternal STATIC editor/core/document/SceneGameplayInspection.cpp)
target_compile_features(HoroEditorSceneGameplayInspectionInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSceneGameplayInspectionInternal
    PUBLIC HoroEngine::FoundationCore HoroEngine::GameplayAuthoringModel HoroEngine::SceneIdentity
    PRIVATE HoroEngine::SceneSourceModel)
set(_horo_editor_scene_gameplay_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-gameplay-inspection")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/SceneGameplayInspection.h"
    "${_horo_editor_scene_gameplay_headers}/editor/core/document/SceneGameplayInspection.h")
target_include_directories(HoroEditorSceneGameplayInspectionInternal PUBLIC "$<BUILD_INTERFACE:${_horo_editor_scene_gameplay_headers}>")
