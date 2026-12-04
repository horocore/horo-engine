add_library(HoroEditorRenderGraphPaneInternal STATIC EXCLUDE_FROM_ALL RenderGraphInspectionPane.cpp)
target_compile_features(HoroEditorRenderGraphPaneInternal PUBLIC cxx_std_20)

set(render_graph_headers "${CMAKE_CURRENT_BINARY_DIR}/include")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/RenderGraphInspectionPane.h"
    "${render_graph_headers}/RenderGraphInspectionPane.h")
target_include_directories(HoroEditorRenderGraphPaneInternal PUBLIC "$<BUILD_INTERFACE:${render_graph_headers}>")
target_link_libraries(HoroEditorRenderGraphPaneInternal
    PUBLIC HoroEditorGlobalDockContract HoroEngine::RenderGraphInspection
    PRIVATE HoroEditorPresentationContracts HoroEngine::EditorDesignSystem HoroEngine::EditorUiTable)
