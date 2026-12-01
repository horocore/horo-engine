include(HoroCliHeadlessPolicy)

horo_add_isolated_sources(cmake/HostProtocolTargets.cmake)
include("${PROJECT_SOURCE_DIR}/apps/shared/workspace/Targets.cmake")
include("${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host/WorkspaceLiveTargets.cmake")
horo_verify_dependency_direction(TARGETS HoroWorkspaceLivePipeInternal HoroWorkspaceLiveProtocolInternal HoroWorkspaceLiveCliInternal)
horo_configure_host_protocol_build()
horo_add_isolated_tests(cmake/HoroHostProtocolTests.cmake)
