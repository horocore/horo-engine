include("${PROJECT_SOURCE_DIR}/cmake/HoroMeshData.cmake")
include("${PROJECT_SOURCE_DIR}/src/cmake/RenderGraphDataTargets.cmake")
include("${PROJECT_SOURCE_DIR}/src/cmake/RenderLightTargets.cmake")
include("${PROJECT_SOURCE_DIR}/src/cmake/RenderSceneDataTargets.cmake")

add_library(HoroShaderContracts STATIC ${HORO_SHADER_CONTRACT_SOURCES})
add_library(HoroEngine::ShaderContracts ALIAS HoroShaderContracts)
target_compile_features(HoroShaderContracts PUBLIC cxx_std_20)
# The JSON codec header is a private build input and is not an SDK target.
target_include_directories(HoroShaderContracts PRIVATE
        $<TARGET_PROPERTY:HoroFoundationJsonInternal,INTERFACE_INCLUDE_DIRECTORIES>)
add_dependencies(HoroShaderContracts HoroFoundationJsonInternal)
target_link_libraries(HoroShaderContracts PUBLIC HoroEngine::Foundation PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroRenderMaterialData STATIC ${HORO_RENDER_MATERIAL_DATA_SOURCES})
add_library(HoroEngine::RenderMaterialData ALIAS HoroRenderMaterialData)
target_compile_features(HoroRenderMaterialData PUBLIC cxx_std_20)
target_link_libraries(HoroRenderMaterialData PUBLIC HoroEngine::Foundation HoroEngine::RenderSurface HoroEngine::ShaderContracts)

include("${CMAKE_CURRENT_LIST_DIR}/VfxFrameTargets.cmake")

add_library(HoroVfxRenderData STATIC ${HORO_VFX_RENDER_DATA_SOURCES})
add_library(HoroEngine::VfxRenderData ALIAS HoroVfxRenderData)
target_compile_features(HoroVfxRenderData PUBLIC cxx_std_20)
target_link_libraries(HoroVfxRenderData PUBLIC HoroEngine::Foundation HoroEngine::VfxFrameContracts
        HoroEngine::RenderGraphData HoroEngine::ShaderContracts HoroEngine::VfxSimulationData)

add_library(HoroRenderApi STATIC ${HORO_RENDER_API_SOURCES})
add_library(HoroEngine::RenderApi ALIAS HoroRenderApi)

target_compile_features(HoroRenderApi PUBLIC cxx_std_20)
target_link_libraries(HoroRenderApi PUBLIC HoroEngine::Foundation HoroEngine::VfxSimulationData HoroEngine::VisualAccessibility
        HoroEngine::MeshData HoroEngine::RenderSurface HoroEngine::RenderSceneData HoroEngine::ShaderContracts
        HoroEngine::RenderGraphData HoroEngine::RenderMaterialData HoroEngine::VfxRenderData)

add_library(HoroRenderBackendRegistry STATIC ${HORO_RENDER_REGISTRY_SOURCES})
add_library(HoroEngine::RenderBackendRegistry ALIAS HoroRenderBackendRegistry)

target_compile_features(HoroRenderBackendRegistry PUBLIC cxx_std_20)
target_link_libraries(HoroRenderBackendRegistry PUBLIC HoroEngine::RenderApi)
