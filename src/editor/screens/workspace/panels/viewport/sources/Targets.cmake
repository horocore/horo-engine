add_library(HoroEditorWorldSourceViewportInternal STATIC
    "${CMAKE_CURRENT_LIST_DIR}/WorldSourceViewportTool.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/WorldSourceShapeControls.cpp")
target_compile_features(HoroEditorWorldSourceViewportInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorldSourceViewportInternal
    PUBLIC HoroEngine::EditorWorldSourceGeometry HoroEditorViewportCameraInternal HoroThirdParty::ImGui
    PRIVATE HoroEditorGuiContext HoroEditorViewportProjectionInternal HoroEngine::EditorDesignSystem
        HoroEngine::EditorLocalization HoroEngine::EditorTheme HoroEditorGuiLiveApi)

set(_horo_world_source_viewport_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-world-source-viewport")
foreach(header IN ITEMS WorldSourceViewportTool.h WorldSourceShapeControls.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_world_source_viewport_headers}/editor/screens/workspace/panels/viewport/sources/${header}")
endforeach()
target_include_directories(HoroEditorWorldSourceViewportInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_world_source_viewport_headers}>")
