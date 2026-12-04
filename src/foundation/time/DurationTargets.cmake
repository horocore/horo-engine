# Shared non-installed checked duration arithmetic; no host or UI authority crosses this boundary.
add_library(HoroRationalDurationInternal INTERFACE)
target_include_directories(HoroRationalDurationInternal INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/foundation/time/internal>)
target_link_libraries(HoroRationalDurationInternal INTERFACE HoroEngine::Foundation)
