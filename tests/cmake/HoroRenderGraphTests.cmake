add_executable(HoroRenderGraphTests
    unit/runtime/renderer/RenderGraphTests.cpp
    unit/runtime/renderer/RenderGraphValidationTests.cpp
    unit/runtime/renderer/RenderGraphExecutionTests.cpp
    unit/runtime/renderer/RenderGraphSynchronizationTests.cpp)
target_link_libraries(HoroRenderGraphTests PRIVATE HoroEngine::RenderGraphData)

add_executable(HoroRenderGraphInspectionTests unit/runtime/renderer/RenderGraphInspectionTests.cpp)
target_link_libraries(HoroRenderGraphInspectionTests PRIVATE HoroEngine::RenderGraphInspection nlohmann_json::nlohmann_json)

add_executable(HoroRenderGraphLifetimeTests unit/runtime/renderer/RenderGraphLifetimeTests.cpp)
target_link_libraries(HoroRenderGraphLifetimeTests PRIVATE HoroEngine::RenderGraphData)

foreach(target IN ITEMS HoroRenderGraphTests HoroRenderGraphInspectionTests HoroRenderGraphLifetimeTests)
    horo_register_catch_test(${target} LABELS "native;renderer;headless")
endforeach()
