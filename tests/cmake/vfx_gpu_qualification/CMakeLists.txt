cmake_minimum_required(VERSION 3.25)
project(VfxGpuReportTests NONE)
include(../HoroVfxGpuQualification.cmake)
enable_testing()

# CMake rejects Catch filters. No graphics device is needed to exercise the failure path.
add_executable(InvalidSmoke IMPORTED)
set_property(TARGET InvalidSmoke PROPERTY IMPORTED_LOCATION "${CMAKE_COMMAND}")
foreach(backend IN ITEMS Vulkan Metal)
    horo_add_vfx_gpu_qualification("${backend}" InvalidSmoke)
    add_test(NAME "Failed${backend}Report" COMMAND "${CMAKE_COMMAND}"
        "-DBACKEND=${backend}" -P "${CMAKE_CURRENT_SOURCE_DIR}/CheckFailedRun.cmake")
    set_tests_properties("Failed${backend}Report" PROPERTIES RUN_SERIAL TRUE)
endforeach()
