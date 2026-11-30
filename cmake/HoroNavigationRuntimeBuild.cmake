set(navigation_sources
    runtime/navigation/AuthoringTargets.cmake
    runtime/navigation/RuntimeTargets.cmake)
if(BUILD_TESTING)
    list(APPEND navigation_sources runtime/navigation/PortableProviderTargets.cmake)
endif()

horo_add_isolated_sources(${navigation_sources})
horo_verify_isolated_links(HoroNavigationRuntime
    HoroNavigationBakeJobs HoroNavigationApi HoroNavigationAuthoringModel HoroFoundation)
horo_add_isolated_tests(cmake/HoroNavigationRuntimeTests.cmake)
