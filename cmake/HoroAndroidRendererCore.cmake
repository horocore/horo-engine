# Compile the real portable renderer core for the explicitly selected Android development profile.
# The source inventories and dependency pins are shared with src/CMakeLists.txt.
include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/HoroCoreSourceSets.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/HoroRendererCoreDependencies.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/HoroJsonDependency.cmake")

function(horo_add_android_foundation_core)
    horo_populate_json()
    set(source_root "${PROJECT_SOURCE_DIR}/src")

    set(core_sources ${HORO_FOUNDATION_CORE_SOURCES})
    # The package qualification already compiles the UTF-8 collector helper.
    list(REMOVE_ITEM core_sources "foundation/text/Utf8.cpp")
    list(TRANSFORM core_sources PREPEND "${source_root}/")
    target_sources(HoroFoundationCore PRIVATE ${core_sources})
    target_compile_definitions(HoroFoundationCore PUBLIC HORO_ENABLE_TELEMETRY=0)

    set(host_sources ${HORO_FOUNDATION_HOST_SOURCES})
    list(TRANSFORM host_sources PREPEND "${source_root}/")
    add_library(HoroFoundation STATIC ${host_sources})
    add_library(HoroEngine::Foundation ALIAS HoroFoundation)
    target_link_libraries(HoroFoundation PUBLIC HoroEngine::FoundationCore)
    foreach(target IN ITEMS HoroFoundationCore HoroFoundation)
        target_include_directories(${target} PRIVATE
            "$<TARGET_PROPERTY:nlohmann_json::nlohmann_json,INTERFACE_INCLUDE_DIRECTORIES>")
    endforeach()
endfunction()

function(horo_add_android_renderer_core)
    horo_add_android_foundation_core()
    horo_populate_renderer_vulkan_headers()
    set(source_root "${PROJECT_SOURCE_DIR}/src")

    add_library(HoroFoundationJsonInternal INTERFACE)
    target_include_directories(HoroFoundationJsonInternal INTERFACE "${source_root}/foundation/json")
    target_link_libraries(HoroFoundationJsonInternal INTERFACE nlohmann_json::nlohmann_json)

    add_library(HoroVfxSimulationData STATIC "${source_root}/runtime/vfx/simulation/ParticleSimulationData.cpp")
    add_library(HoroEngine::VfxSimulationData ALIAS HoroVfxSimulationData)
    target_link_libraries(HoroVfxSimulationData PUBLIC HoroEngine::Foundation)

    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/HoroMeshData.cmake")
    include("${PROJECT_SOURCE_DIR}/src/cmake/RenderLightTargets.cmake")

    add_library(HoroRenderSurface STATIC)
    add_library(HoroEngine::RenderSurface ALIAS HoroRenderSurface)
    foreach(source IN LISTS HORO_RENDER_SURFACE_SOURCES)
        target_sources(HoroRenderSurface PRIVATE "${source_root}/${source}")
    endforeach()
    target_link_libraries(HoroRenderSurface PUBLIC HoroEngine::Foundation)

    add_library(HoroRenderSceneData STATIC)
    add_library(HoroEngine::RenderSceneData ALIAS HoroRenderSceneData)
    foreach(source IN LISTS HORO_RENDER_SCENE_DATA_SOURCES)
        target_sources(HoroRenderSceneData PRIVATE "${source_root}/${source}")
    endforeach()
    target_link_libraries(HoroRenderSceneData
        PUBLIC HoroEngine::Foundation HoroEngine::MeshData HoroEngine::RenderSurface HoroEngine::RenderLightTypes)

    add_library(HoroShaderContracts STATIC)
    add_library(HoroEngine::ShaderContracts ALIAS HoroShaderContracts)
    foreach(source IN LISTS HORO_SHADER_CONTRACT_SOURCES)
        target_sources(HoroShaderContracts PRIVATE "${source_root}/${source}")
    endforeach()
    target_link_libraries(HoroShaderContracts PUBLIC HoroEngine::Foundation PRIVATE HoroFoundationJsonInternal)

    add_library(HoroRenderGraphData STATIC)
    add_library(HoroEngine::RenderGraphData ALIAS HoroRenderGraphData)
    foreach(source IN LISTS HORO_RENDER_GRAPH_DATA_SOURCES)
        target_sources(HoroRenderGraphData PRIVATE "${source_root}/${source}")
    endforeach()
    target_link_libraries(HoroRenderGraphData PUBLIC HoroEngine::Foundation HoroEngine::RenderSurface)

    add_library(HoroRenderMaterialData STATIC)
    add_library(HoroEngine::RenderMaterialData ALIAS HoroRenderMaterialData)
    foreach(source IN LISTS HORO_RENDER_MATERIAL_DATA_SOURCES)
        target_sources(HoroRenderMaterialData PRIVATE "${source_root}/${source}")
    endforeach()
    target_link_libraries(HoroRenderMaterialData PUBLIC HoroEngine::Foundation HoroEngine::RenderSurface HoroEngine::ShaderContracts)

    add_library(HoroVfxRenderData STATIC)
    add_library(HoroEngine::VfxRenderData ALIAS HoroVfxRenderData)
    foreach(source IN LISTS HORO_VFX_RENDER_DATA_SOURCES)
        target_sources(HoroVfxRenderData PRIVATE "${source_root}/${source}")
    endforeach()
    target_link_libraries(HoroVfxRenderData PUBLIC HoroEngine::Foundation HoroEngine::RenderMaterialData
        HoroEngine::RenderGraphData HoroEngine::VfxSimulationData)

    add_library(HoroRenderApi STATIC)
    add_library(HoroEngine::RenderApi ALIAS HoroRenderApi)
    foreach(source IN LISTS HORO_RENDER_API_SOURCES)
        target_sources(HoroRenderApi PRIVATE "${source_root}/${source}")
    endforeach()
    target_link_libraries(HoroRenderApi PUBLIC HoroEngine::Foundation HoroEngine::VfxSimulationData HoroEngine::MeshData
        HoroEngine::RenderSurface HoroEngine::RenderSceneData HoroEngine::ShaderContracts HoroEngine::RenderGraphData
        HoroEngine::RenderMaterialData HoroEngine::VfxRenderData)

    add_library(HoroRenderBackendRegistry STATIC)
    add_library(HoroEngine::RenderBackendRegistry ALIAS HoroRenderBackendRegistry)
    foreach(source IN LISTS HORO_RENDER_REGISTRY_SOURCES)
        target_sources(HoroRenderBackendRegistry PRIVATE "${source_root}/${source}")
    endforeach()
    target_link_libraries(HoroRenderBackendRegistry PUBLIC HoroEngine::RenderApi)

    # Only this existing owner's lifecycle contract is used by the qualification host.
    add_library(HoroPlatform STATIC
        "${source_root}/platform/PlatformErrors.cpp"
        "${source_root}/platform/android/AndroidLifecycle.cpp"
        "${source_root}/platform/android/AndroidLifecycleAdapter.cpp")
    add_library(HoroEngine::Platform ALIAS HoroPlatform)
    target_link_libraries(HoroPlatform PUBLIC HoroEngine::Foundation)

    foreach(target IN ITEMS HoroVfxSimulationData HoroRenderSurface HoroRenderSceneData HoroShaderContracts
            HoroRenderGraphData HoroRenderMaterialData HoroVfxRenderData HoroRenderApi HoroRenderBackendRegistry HoroPlatform)
        target_compile_features(${target} PUBLIC cxx_std_20)
        set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    endforeach()
endfunction()
