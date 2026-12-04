set(HORO_PLATFORM_FILE_API_PATH_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/platform_file_api_path_headers")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/platform/NativeFileApiPath.h"
    "${HORO_PLATFORM_FILE_API_PATH_HEADERS}/NativeFileApiPath.h")
add_library(HoroPlatformFileApiPathInternal INTERFACE)
target_compile_features(HoroPlatformFileApiPathInternal INTERFACE cxx_std_20)
target_include_directories(HoroPlatformFileApiPathInternal INTERFACE "${HORO_PLATFORM_FILE_API_PATH_HEADERS}")
