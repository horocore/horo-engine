add_executable(HoroRenderMetalTests
        support/AllocationProbe.cpp
        unit/runtime/renderer/MetalDrawableAcquisitionTests.mm
        unit/runtime/renderer/MetalPresentationFeedbackTests.cpp
        unit/runtime/renderer/MetalParallelWorkTests.cpp
        unit/runtime/renderer/MetalParallelLeaseTests.cpp
        unit/runtime/renderer/MetalRecordingActivityTests.cpp
        unit/runtime/renderer/MetalParallelCompletionTests.mm
        unit/runtime/renderer/MetalCommandExecutionTests.cpp
        unit/runtime/renderer/MetalDeviceCapabilityTests.cpp
        unit/runtime/renderer/MetalRenderBackendTests.cpp
        unit/runtime/renderer/MetalRenderBackendQualificationTests.cpp
        unit/runtime/renderer/MetalResourceFormatsTests.mm
        unit/runtime/renderer/MetalResourcePolicyTests.cpp
)

target_compile_features(HoroRenderMetalTests PRIVATE cxx_std_20)
# These .mm files use the CXX driver but share ARC-owned types with production.
set_source_files_properties(
        unit/runtime/renderer/MetalDrawableAcquisitionTests.mm
        unit/runtime/renderer/MetalParallelCompletionTests.mm
        unit/runtime/renderer/MetalResourceFormatsTests.mm
        PROPERTIES COMPILE_OPTIONS "-fobjc-arc"
)
target_include_directories(HoroRenderMetalTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src
        ${PROJECT_SOURCE_DIR}/tests/support
)
target_link_libraries(HoroRenderMetalTests
        PRIVATE
        HoroEngine::RenderFrontend
        HoroEngine::RenderMetal
)
horo_register_catch_test(HoroRenderMetalTests LABELS "native")
