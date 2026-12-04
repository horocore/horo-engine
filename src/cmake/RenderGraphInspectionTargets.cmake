add_library(HoroRenderGraphInspection STATIC
    "${PROJECT_SOURCE_DIR}/src/runtime/renderer/api/RenderGraphInspection.cpp"
    "${PROJECT_SOURCE_DIR}/src/runtime/renderer/api/RenderGraphInspectionErrors.cpp"
    "${PROJECT_SOURCE_DIR}/src/runtime/renderer/api/RenderGraphInspectionExport.cpp")
add_library(HoroEngine::RenderGraphInspection ALIAS HoroRenderGraphInspection)
target_compile_features(HoroRenderGraphInspection PUBLIC cxx_std_20)
target_link_libraries(HoroRenderGraphInspection PUBLIC HoroEngine::RenderGraphData)
