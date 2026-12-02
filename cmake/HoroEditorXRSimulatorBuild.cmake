include(HoroImGuiDependency)

horo_add_isolated_sources(
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    cmake/RenderSurfaceTargets.cmake
    cmake/XRRuntimeTargets.cmake
    runtime/xr/input/Targets.cmake
    runtime/xr/simulator/Targets.cmake
    editor/localization/Targets.cmake
    editor/xr/ControlsViewTargets.cmake)
horo_verify_isolated_links(HoroEditorXRSimulatorControlsViewInternal
    HoroXRSimulator HoroXRRuntime HoroXRRuntimeHostInterface HoroXRInputBindings HoroXRCoreApi HoroXRViewPlan
    HoroRenderSurface HoroInput HoroInputPresentation HoroFoundation HoroEditorLocalization HoroThirdPartyImGui nlohmann_json)
horo_add_isolated_tests(cmake/HoroXRSimulatorTests.cmake)
