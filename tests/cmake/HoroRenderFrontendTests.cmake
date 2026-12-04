add_library(HoroRenderFrontendTestSupport STATIC unit/runtime/renderer/RenderFrontendTestSupport.cpp)
target_link_libraries(HoroRenderFrontendTestSupport
    PUBLIC HoroEngine::RenderFrontend HoroEngine::RenderNull Catch2::Catch2
    PRIVATE HoroRenderExternalImagesInterface)

add_executable(HoroRenderFrontendTests
        support/AllocationProbe.cpp
        unit/runtime/renderer/RenderParallelWorkTests.cpp
        unit/runtime/renderer/RenderFrameInputTests.cpp
        unit/runtime/renderer/RenderGraphResourceLeaseTests.cpp
        unit/runtime/renderer/RenderGraphTemplateTests.cpp
        unit/runtime/renderer/RenderGraphTransientResourceTests.cpp
        unit/runtime/renderer/RenderGraphTransientReservationTests.cpp
        unit/runtime/renderer/RenderFrontendTests.cpp
        unit/runtime/renderer/ImageProviderRegistryTests.cpp
        unit/runtime/renderer/RenderFrontendLightPreparationTests.cpp
        unit/runtime/renderer/RenderGraphMaterialRasterTests.cpp
        unit/runtime/renderer/RenderGraphMaterialRetentionBoundaryTests.cpp
        unit/runtime/renderer/RenderSubmissionAllocatorTests.cpp
        unit/runtime/renderer/RenderFrontendAdmissionTests.cpp
        unit/runtime/renderer/RenderFrontendColorTextureAdmissionTests.cpp
        unit/runtime/renderer/RenderMultiviewContentsTests.cpp
        unit/runtime/renderer/RenderFrontendLifecycleTests.cpp
        unit/runtime/renderer/RenderFrontendGuiCompositionTests.cpp
        unit/runtime/renderer/RenderFrontendPresentationTests.cpp
        unit/runtime/renderer/RenderFrontendRecoveryTests.cpp
        unit/runtime/renderer/RenderFrontendReconstructionSubmissionTests.cpp
        unit/runtime/renderer/RenderFrontendReservationTests.cpp
        unit/runtime/renderer/RenderMemoryCostQueryContractTests.cpp
        unit/runtime/renderer/RenderFrontendInspectionTests.cpp
        unit/runtime/renderer/RenderReadbackTests.cpp
        unit/runtime/renderer/RenderTransferTests.cpp
        unit/runtime/renderer/RenderResourceRegistryTests.cpp
        unit/runtime/renderer/VfxGpuInventoryLeaseTests.cpp
        unit/runtime/renderer/RenderResourceRegistryRollbackTests.cpp
        unit/runtime/renderer/RenderNativeRetirementTests.cpp
        unit/runtime/renderer/RenderFrontendClosingTests.cpp
        unit/runtime/renderer/UiPaintFrameBufferPoolTests.cpp
)

target_compile_features(HoroRenderFrontendTests PRIVATE cxx_std_20)
target_include_directories(HoroRenderFrontendTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/runtime/renderer/frontend
        ${PROJECT_SOURCE_DIR}/tests
)
target_link_libraries(HoroRenderFrontendTests
        PRIVATE
        HoroRenderGraphContentsInternal
        HoroRenderGraphTemplateInterface
        HoroRenderExternalImagesInterface
        HoroRenderFrontendTestSupport
)

horo_collect_linked_targets(render_frontend_test_dependencies HoroRenderFrontendTests)
foreach(owner HoroRuntimeUiCore HoroRuntimeUi HoroTerrainRenderIntegration HoroWorldStreaming HoroVfxApi)
    if(owner IN_LIST render_frontend_test_dependencies)
        message(FATAL_ERROR "HoroRenderFrontendTests reaches ${owner}. Link producer code to its renderer integration suite.")
    endif()
endforeach()

horo_register_catch_test(HoroRenderFrontendTests LABELS "native")

add_executable(HoroRenderMemoryBudgetTests
        support/AllocationProbe.cpp
        unit/runtime/renderer/RenderMemoryBudgetTests.cpp
)
target_compile_features(HoroRenderMemoryBudgetTests PRIVATE cxx_std_20)
target_include_directories(HoroRenderMemoryBudgetTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRenderMemoryBudgetTests PRIVATE HoroEngine::RenderFrontend)
horo_register_catch_test(HoroRenderMemoryBudgetTests LABELS "native")

add_executable(HoroRenderBackendRegistryTests
    unit/runtime/renderer/RenderBackendRegistryTests.cpp
    unit/runtime/renderer/RenderCapabilitiesTests.cpp)
target_include_directories(HoroRenderBackendRegistryTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(HoroRenderBackendRegistryTests PRIVATE HoroEngine::RenderNull)
horo_register_catch_test(HoroRenderBackendRegistryTests LABELS "native")
