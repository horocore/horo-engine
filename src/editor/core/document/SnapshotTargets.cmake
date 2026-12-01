add_library(HoroEditorSceneDocumentSnapshotInternal INTERFACE)
target_link_libraries(HoroEditorSceneDocumentSnapshotInternal INTERFACE
    HoroEngine::SceneSourceModel HoroEditorDocumentRevisionInternal)
set(_horo_editor_scene_snapshot_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-scene-document-snapshot")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/SceneDocumentSnapshot.h"
    "${_horo_editor_scene_snapshot_headers}/editor/core/document/SceneDocumentSnapshot.h")
target_include_directories(HoroEditorSceneDocumentSnapshotInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_editor_scene_snapshot_headers}>")
