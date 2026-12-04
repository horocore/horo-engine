include(HoroCliHeadlessPolicy)

horo_add_isolated_sources(
    cmake/HostProtocolTargets.cmake
    platform/ProcessContractTargets.cmake)
include("${PROJECT_SOURCE_DIR}/apps/shared/workspace/Targets.cmake")
include("${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host/NativeCliInvocationTargets.cmake")
include("${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host/WorkspaceLiveTargets.cmake")
horo_verify_dependency_direction(TARGETS HoroWorkspaceLivePipeInternal HoroWorkspaceLiveProtocolInternal HoroWorkspaceLiveCliInternal
    HoroNativeCliInvocationInternal)
horo_configure_host_protocol_build()
horo_add_isolated_tests(cmake/HoroHostProtocolTests.cmake)
