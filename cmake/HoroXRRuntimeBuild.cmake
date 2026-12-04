horo_add_isolated_sources(
    cmake/RenderSurfaceTargets.cmake
    cmake/XRRuntimeTargets.cmake)
horo_verify_isolated_links(HoroXRRuntime HoroXRViewPlan HoroXRCoreApi HoroRenderSurface HoroRenderResourceIdentity HoroFoundation)
horo_add_isolated_tests(cmake/HoroXRRuntimeTests.cmake)
