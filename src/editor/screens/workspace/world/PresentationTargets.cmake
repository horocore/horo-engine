add_library(HoroEditorWorldLayerPresentationInternal STATIC
    editor/screens/workspace/world/WorldLayerOutliner.cpp
    editor/modals/world_layer/CreateWorldLayerModal.cpp)
target_compile_features(HoroEditorWorldLayerPresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorldLayerPresentationInternal
    PUBLIC HoroEditorGuiContext HoroEngine::EditorModalHost HoroEngine::EditorWorldDocumentTypes
    PRIVATE HoroEditorGuiLiveApi HoroEngine::EditorDesignSystem)

set(_horo_world_layer_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-world-layer-presentation")
foreach(header IN ITEMS
    editor/screens/workspace/world/WorldLayerOutliner.h
    editor/modals/world_layer/CreateWorldLayerModal.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${_horo_world_layer_headers}/${header}")
endforeach()
target_include_directories(HoroEditorWorldLayerPresentationInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_world_layer_headers}>")
