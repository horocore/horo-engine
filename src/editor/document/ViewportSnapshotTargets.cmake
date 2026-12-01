add_library(HoroEditorViewportSnapshotInternal STATIC editor/document/EditorViewportSceneSnapshot.cpp)
target_compile_features(HoroEditorViewportSnapshotInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorViewportSnapshotInternal PUBLIC
    HoroEngine::EditorViewportScene HoroEngine::PrimitiveMesh HoroEditorDocumentRevisionInternal
    HoroEditorScenePresentationValuesInternal)

set(_horo_editor_snapshot_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-viewport-snapshot")
foreach(header IN ITEMS EditorViewportSceneSnapshot.h EditorAssetMeshTypes.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}" "${_horo_editor_snapshot_headers}/editor/document/${header}")
endforeach()
target_include_directories(HoroEditorViewportSnapshotInternal PUBLIC "$<BUILD_INTERFACE:${_horo_editor_snapshot_headers}>")
