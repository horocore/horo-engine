# Native SDK dependencies shared by the product and standalone renderer profiles.
include_guard(GLOBAL)
include(FetchContent)

set(HORO_VULKAN_HEADERS_REVISION "29f979ee5aa58b7b005f805ea8df7a855c39ff37")

function(horo_populate_renderer_vulkan_headers)
    if(TARGET Vulkan::Headers)
        return()
    endif()
    set(VULKAN_HEADERS_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
    # Horo's native backends use Vulkan::Headers. The upstream C++ module
    # otherwise enters the default build on module-capable toolchains.
    set(VULKAN_HEADERS_ENABLE_MODULE OFF)
    FetchContent_Declare(VulkanHeaders
        BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/vulkanheaders-build"
        GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
        GIT_TAG "${HORO_VULKAN_HEADERS_REVISION}"
        GIT_SHALLOW FALSE)
    FetchContent_MakeAvailable(VulkanHeaders)
endfunction()

function(horo_populate_renderer_opengl)
    find_package(OpenGL REQUIRED)
    add_library(HoroThirdPartyGlad STATIC "${PROJECT_SOURCE_DIR}/vendor/glad/src/gl.c")
    add_library(HoroThirdParty::Glad ALIAS HoroThirdPartyGlad)
    target_include_directories(HoroThirdPartyGlad PUBLIC "${PROJECT_SOURCE_DIR}/vendor/glad/include")
endfunction()
