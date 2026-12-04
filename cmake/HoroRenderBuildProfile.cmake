include(HoroHarfBuzzDependency)

set(horo_render_api_fragments
    cmake/FoundationJsonTargets.cmake
    runtime/accessibility/VisualTargets.cmake
    runtime/vfx/simulation/Targets.cmake
    runtime/renderer/api/Targets.cmake
    runtime/renderer/BackendContractTargets.cmake)
set(horo_render_api_dependencies
    HoroFoundation HoroVisualAccessibility HoroVfxSimulationData HoroMeshData
    HoroRenderSurface HoroRenderResourceIdentity HoroRenderLightTypes HoroRenderSceneData HoroShaderContracts
    HoroRenderGraphData HoroRenderMaterialData HoroVfxFrameContracts HoroVfxRenderData HoroRenderApi
    HoroRenderBackendRegistry nlohmann_json)

set(horo_render_frontend_fragments
    cmake/AssetIdentityTargets.cmake
    runtime/ui/SceneContractTargets.cmake
    runtime/ui/paint/Targets.cmake
    runtime/ui/text/GlyphResourcesTargets.cmake
    runtime/renderer/frontend/Targets.cmake)

function(horo_add_native_renderer_profile target fragment test_fragment)
    cmake_parse_arguments(PARSE_ARGV 3 ARG "FRONTEND_TESTS" "" "DEPENDENCIES")
    if(ARG_UNPARSED_ARGUMENTS OR ARG_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid renderer profile arguments for ${target}")
    endif()

    set(fragments ${horo_render_api_fragments} "${fragment}")
    if(BUILD_TESTING AND ARG_FRONTEND_TESTS)
        horo_add_harfbuzz_dependency()
        list(APPEND fragments ${horo_render_frontend_fragments})
    endif()
    horo_add_isolated_sources(${fragments})
    horo_verify_isolated_links("${target}" ${horo_render_api_dependencies} ${ARG_DEPENDENCIES})
    horo_add_isolated_tests("${test_fragment}")
endfunction()
