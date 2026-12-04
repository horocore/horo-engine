# Shared by the full engine and the isolated Editor Core build.

include("${PROJECT_SOURCE_DIR}/cmake/HoroCoreSourceSets.cmake")

add_library(HoroFoundationCore STATIC ${HORO_FOUNDATION_CORE_SOURCES})
add_library(HoroEngine::FoundationCore ALIAS HoroFoundationCore)
set_target_properties(HoroFoundationCore PROPERTIES EXPORT_NAME FoundationCore POSITION_INDEPENDENT_CODE ON)
target_compile_features(HoroFoundationCore PUBLIC cxx_std_20)
target_compile_definitions(HoroFoundationCore PUBLIC HORO_ENABLE_TELEMETRY=$<BOOL:${HORO_ENABLE_TELEMETRY}>)
target_include_directories(HoroFoundationCore PRIVATE
        $<TARGET_PROPERTY:nlohmann_json::nlohmann_json,INTERFACE_INCLUDE_DIRECTORIES>)

add_library(HoroFoundation STATIC ${HORO_FOUNDATION_HOST_SOURCES})

add_library(HoroEngine::Foundation ALIAS HoroFoundation)
set_target_properties(HoroFoundation PROPERTIES EXPORT_NAME Foundation POSITION_INDEPENDENT_CODE ON)

target_compile_features(HoroFoundation PUBLIC cxx_std_20)
target_link_libraries(HoroFoundation PUBLIC HoroEngine::FoundationCore)
target_include_directories(HoroFoundation
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
        PRIVATE
        $<TARGET_PROPERTY:nlohmann_json::nlohmann_json,INTERFACE_INCLUDE_DIRECTORIES>
)

# The native owner implements only this staged, non-installed lease-state contract.
add_library(HoroPublicationLockInternal INTERFACE)
set(_horo_publication_lock_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/publication-lock")
file(MAKE_DIRECTORY "${_horo_publication_lock_headers}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/foundation/PublicationLockState.h"
    "${_horo_publication_lock_headers}/PublicationLockState.h")
target_include_directories(HoroPublicationLockInternal INTERFACE "${_horo_publication_lock_headers}")
target_include_directories(HoroFoundation PRIVATE
        "$<TARGET_PROPERTY:HoroPublicationLockInternal,INTERFACE_INCLUDE_DIRECTORIES>")
