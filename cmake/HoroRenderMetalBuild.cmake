if(NOT APPLE)
    message(FATAL_ERROR "The Metal renderer profile requires an Apple target")
endif()

include(HoroRenderBuildProfile)
horo_add_native_renderer_profile(HoroRenderMetal runtime/renderer/modules/metal/Targets.cmake
    cmake/HoroRenderMetalTests.cmake FRONTEND_TESTS)
