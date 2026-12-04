add_library(HoroWorkspaceLiveCliInternal STATIC
    "${CMAKE_CURRENT_LIST_DIR}/WorkspaceLiveCli.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/WorkspaceLiveCliEntry.cpp")
target_compile_features(HoroWorkspaceLiveCliInternal PUBLIC cxx_std_20)
set(workspace_cli_headers "${CMAKE_CURRENT_BINARY_DIR}/workspace_cli_headers")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/WorkspaceLiveCli.h"
    "${workspace_cli_headers}/WorkspaceLiveCli.h")
target_include_directories(HoroWorkspaceLiveCliInternal PUBLIC "$<BUILD_INTERFACE:${workspace_cli_headers}>")
target_link_libraries(HoroWorkspaceLiveCliInternal PUBLIC HoroEngine::CliHost
    PRIVATE HoroNativeCliInvocationInternal HoroWorkspaceLivePipeInternal HoroWorkspaceLiveProtocolInternal)
