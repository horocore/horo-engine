add_library(HoroEditorScenePersistenceValuesInternal INTERFACE)
target_link_libraries(HoroEditorScenePersistenceValuesInternal INTERFACE HoroEditorDocumentRevisionInternal)
set(_horo_scene_persistence_values_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-persistence-values")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/ScenePersistenceValues.h"
    "${_horo_scene_persistence_values_headers}/editor/core/document/ScenePersistenceValues.h")
target_include_directories(HoroEditorScenePersistenceValuesInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_scene_persistence_values_headers}>")

add_library(HoroEditorSceneFileWatchInternal STATIC
    editor/core/document/SceneFileInspection.cpp
    editor/core/document/SceneFileWatchService.cpp)
target_compile_features(HoroEditorSceneFileWatchInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSceneFileWatchInternal
    PUBLIC HoroEditorScenePersistenceValuesInternal HoroEngine::FoundationCore
    PRIVATE HoroEngine::Foundation HoroSceneSourceFilesInternal)
set(_horo_scene_file_watch_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-file-watch")
foreach(header SceneFileInspection.h SceneFileWatchService.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_scene_file_watch_headers}/editor/core/document/${header}")
endforeach()
target_include_directories(HoroEditorSceneFileWatchInternal PUBLIC "$<BUILD_INTERFACE:${_horo_scene_file_watch_headers}>")
