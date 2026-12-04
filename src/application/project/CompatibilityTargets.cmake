add_library(HoroProjectCompatibility STATIC
    application/project/ProjectErrors.cpp
    application/project/ProjectCompatibility.cpp)
add_library(HoroEngine::ProjectCompatibility ALIAS HoroProjectCompatibility)
target_compile_features(HoroProjectCompatibility PUBLIC cxx_std_20)
target_include_directories(HoroProjectCompatibility PRIVATE ${HORO_GENERATED_DIR})
target_link_libraries(HoroProjectCompatibility
    PUBLIC HoroEngine::ProjectVersion HoroEngine::Foundation
    PRIVATE nlohmann_json::nlohmann_json)
add_dependencies(HoroProjectCompatibility HoroProjectCompatibilityCatalog)

add_library(HoroProjectErrorContractsInternal INTERFACE)
target_link_libraries(HoroProjectErrorContractsInternal INTERFACE HoroEngine::ProjectCompatibility)
set(_horo_project_error_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/project-errors")
foreach(header ProjectErrors.h ProjectVersionErrors.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_project_error_headers}/src/application/project/${header}")
endforeach()
target_include_directories(HoroProjectErrorContractsInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_project_error_headers}>")
