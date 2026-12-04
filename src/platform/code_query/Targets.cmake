add_library(HoroProjectReadFilesApi STATIC platform/code_query/ProjectReadFiles.cpp)
add_library(HoroEngine::ProjectReadFilesApi ALIAS HoroProjectReadFilesApi)
target_compile_features(HoroProjectReadFilesApi PUBLIC cxx_std_20)
target_link_libraries(HoroProjectReadFilesApi PUBLIC HoroEngine::Foundation)

add_library(HoroPlatformProjectReadFiles STATIC
    platform/code_query/NativeProjectReadFiles.cpp
    platform/code_query/ProjectReadNativeHandle.cpp)
add_library(HoroEngine::PlatformProjectReadFiles ALIAS HoroPlatformProjectReadFiles)
target_compile_features(HoroPlatformProjectReadFiles PUBLIC cxx_std_20)
target_link_libraries(HoroPlatformProjectReadFiles PUBLIC HoroEngine::ProjectReadFilesApi)
if (WIN32)
    target_sources(HoroPlatformProjectReadFiles PRIVATE platform/code_query/ProjectReadNativeWindows.cpp)
    target_compile_definitions(HoroPlatformProjectReadFiles PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
else ()
    target_sources(HoroPlatformProjectReadFiles PRIVATE platform/code_query/ProjectReadNativePosix.cpp)
endif ()

# Only this existing root-handle contract is shared with the immutable-storage backend.
add_library(HoroRootedFileNativeInternal INTERFACE)
set(_horo_rooted_file_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/rooted-file")
file(MAKE_DIRECTORY "${_horo_rooted_file_headers}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/platform/code_query/ProjectReadNative.h"
    "${_horo_rooted_file_headers}/ProjectReadNative.h")
target_include_directories(HoroRootedFileNativeInternal INTERFACE "${_horo_rooted_file_headers}")

# Native composition builders share handles through a narrow, non-installed contract only.
add_library(HoroRootedProjectOwnersInternal INTERFACE)
set(_horo_project_owner_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/project-owners")
file(MAKE_DIRECTORY "${_horo_project_owner_headers}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/platform/RootedProjectOwnersInternal.h"
    "${_horo_project_owner_headers}/RootedProjectOwnersInternal.h")
target_include_directories(HoroRootedProjectOwnersInternal INTERFACE "${_horo_project_owner_headers}")
target_link_libraries(HoroRootedProjectOwnersInternal INTERFACE HoroEngine::ProjectReadFilesApi HoroRootedFileNativeInternal)
target_link_libraries(HoroPlatformProjectReadFiles PRIVATE HoroRootedProjectOwnersInternal)
