add_library(HoroXROpenXRVulkanEnable2 STATIC
    "${CMAKE_CURRENT_LIST_DIR}/OpenXRVulkanEnable2Binding.cpp")
target_include_directories(HoroXROpenXRVulkanEnable2 PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_LIST_DIR}/host>")
target_compile_definitions(HoroXROpenXRVulkanEnable2 PUBLIC XR_USE_GRAPHICS_API_VULKAN)
target_link_libraries(HoroXROpenXRVulkanEnable2 PUBLIC HoroXROpenXRHostInterface Vulkan::Headers)
target_compile_features(HoroXROpenXRVulkanEnable2 PRIVATE cxx_std_20)
