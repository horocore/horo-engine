add_executable(HoroRenderVulkanTests
    unit/runtime/renderer/VulkanExternalImageTests.cpp
)
if(NOT ANDROID)
    target_sources(HoroRenderVulkanTests PRIVATE
        unit/runtime/renderer/VulkanHostGraphicsRequirementsTests.cpp
        unit/runtime/renderer/VulkanPresentationRuntimeTests.cpp
        unit/runtime/renderer/VulkanPresentationBackendTests.cpp
        unit/runtime/renderer/VulkanRenderBackendTests.cpp
        unit/runtime/renderer/VulkanResourceRuntimeTests.cpp
        unit/runtime/renderer/VulkanShaderRuntimeTests.cpp
        unit/runtime/renderer/VulkanCommandRuntimeTests.cpp
        unit/runtime/renderer/VulkanGraphRuntimeTests.cpp
        unit/runtime/renderer/VulkanTextureUploadTests.cpp
        unit/runtime/renderer/VulkanGuiCommandTests.cpp
    )
endif()
target_compile_features(HoroRenderVulkanTests PRIVATE cxx_std_20)
if (MSVC)
    # The integration fixtures retain bounded by-value XR snapshots and their Result temporaries.
    # Reserve bounded headroom for these snapshots without altering runtime product targets.
    target_link_options(HoroRenderVulkanTests PRIVATE "/STACK:8388608")
endif ()
target_include_directories(HoroRenderVulkanTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/src
        ${PROJECT_SOURCE_DIR}/tests/support
)
target_link_libraries(HoroRenderVulkanTests PRIVATE
        Catch2::Catch2WithMain
        HoroRenderFrontendResourceAccessInternal
        HoroRenderVulkanHostInterface
        HoroEngine::RenderFrontend
        HoroEngine::RenderVulkan
        HoroRenderVulkanExternalImagesInterface
        ${CMAKE_DL_LIBS}
        Vulkan::Headers
)
# The Android external-image contract binary can be run on device or via an explicit emulator.
if(HORO_ISOLATED_BUILD_MODULE AND (NOT ANDROID OR CMAKE_CROSSCOMPILING_EMULATOR))
    horo_register_catch_test(HoroRenderVulkanTests LABELS "native;renderer;vulkan;qualification")
endif()
