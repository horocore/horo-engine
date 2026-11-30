# Non-installed narrow source codec contract; no repository-wide src/include usage requirement is exposed.
add_library(HoroFoundationJsonInternal INTERFACE)
target_include_directories(HoroFoundationJsonInternal INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/foundation/json>)
target_link_libraries(HoroFoundationJsonInternal INTERFACE nlohmann_json::nlohmann_json)
