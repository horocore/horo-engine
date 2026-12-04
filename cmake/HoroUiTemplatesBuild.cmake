include(HoroRuntimeUiCoreProfile)
horo_add_isolated_sources(${horo_runtime_ui_core_fragments}
    cmake/FoundationJsonTargets.cmake
    packages/ResolutionTargets.cmake
    ui_templates/Targets.cmake)
horo_verify_isolated_links(HoroUiTemplateGraph HoroPackageResolution HoroFoundation HoroAssetIdentity nlohmann_json)
horo_verify_isolated_links(HoroUiTemplateInstances
    HoroUiTemplateGraph HoroRuntimeUiCore HoroPackageResolution HoroFoundationJsonInternal
    ${horo_runtime_ui_core_dependencies})
horo_add_isolated_tests(cmake/HoroUiTemplateTests.cmake)
