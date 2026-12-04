include(HoroRenderBuildProfile)
horo_add_harfbuzz_dependency()

horo_add_isolated_sources(${horo_render_api_fragments} ${horo_render_frontend_fragments}
    runtime/renderer/modules/null/Targets.cmake)

horo_verify_isolated_links(HoroRenderFrontend ${horo_render_api_dependencies}
    HoroAssetIdentity HoroRenderGraphInspection HoroRenderExternalImagesInterface
    HoroRenderGraphTemplateInterface HoroUiSceneContracts HoroUiPaintResources HoroUiGlyphResources
    harfbuzz Threads::Threads)

horo_add_isolated_tests(cmake/HoroRenderFrontendTests.cmake)
