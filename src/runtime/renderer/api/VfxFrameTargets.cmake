include("${PROJECT_SOURCE_DIR}/src/cmake/RenderResourceIdentityTargets.cmake")

add_library(HoroVfxFrameContracts STATIC "${CMAKE_CURRENT_LIST_DIR}/GpuParticleLayout.cpp")
add_library(HoroEngine::VfxFrameContracts ALIAS HoroVfxFrameContracts)
target_compile_features(HoroVfxFrameContracts PUBLIC cxx_std_20)
target_link_libraries(HoroVfxFrameContracts PUBLIC HoroEngine::Foundation HoroEngine::RenderResourceIdentity
        HoroEngine::VfxSimulationData)
horo_verify_isolated_links(HoroVfxFrameContracts HoroFoundation HoroRenderResourceIdentity HoroVfxSimulationData)
