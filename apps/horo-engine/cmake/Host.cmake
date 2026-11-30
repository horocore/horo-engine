# Included from apps/CMakeLists.txt; source and binary directories remain scoped to apps/.
include(HoroModuleScriptPackage)
horo_add_module_script_package_target()

add_library(HoroNetworkProductHost STATIC
    horo-engine/composition/network/NetworkProductHost.cpp
    horo-engine/composition/network/NetworkProductSession.cpp
    horo-engine/composition/network/NetworkProductTransport.cpp
    horo-engine/composition/network/HeadlessNetworkServices.cpp
    horo-engine/composition/network/HeadlessReplayArtifact.cpp
    horo-engine/composition/network/HeadlessReplayArtifactComparison.cpp
    horo-engine/composition/network/HeadlessReplayTimeline.cpp
    horo-engine/composition/network/HeadlessNetworkReplication.cpp
    horo-engine/composition/network/HeadlessReplicaAnimationInputs.cpp
    horo-engine/composition/network/HeadlessPrefabIntent.cpp
    horo-engine/composition/network/HeadlessPrefabReplica.cpp
    horo-engine/composition/network/HeadlessNavigationPathScope.cpp
    horo-engine/composition/network/HeadlessAnimationFixed.h
    horo-engine/composition/network/NetworkProductComposition.h
    horo-engine/composition/network/HeadlessSceneLoadBoundary.cpp
    horo-engine/composition/network/HeadlessProjectScene.cpp
    horo-engine/composition/network/HeadlessSimulationAssets.cpp
    horo-engine/composition/network/GameplayWorldComposition.cpp
)
target_compile_features(HoroNetworkProductHost PUBLIC cxx_std_20)
target_link_libraries(HoroNetworkProductHost PRIVATE HoroNetworkModeHostInternal nlohmann_json::nlohmann_json)
target_link_libraries(HoroNetworkProductHost PRIVATE HoroEngine::GameplayVfxSceneIntegration)
target_link_libraries(HoroNetworkProductHost PRIVATE HoroEngine::GameplayAnimationScene)
target_link_libraries(HoroNetworkProductHost PRIVATE HoroEngine::RuntimeUi)
target_link_libraries(HoroNetworkProductHost PRIVATE HoroEngine::Platform HoroEngine::PlatformProjectIo)
target_link_libraries(HoroNetworkProductHost PRIVATE HoroEngine::PrefabProjectSettings HoroEngine::ProjectSurfaceSettings HoroEngine::ProjectSettings)
target_link_libraries(HoroNetworkProductHost PRIVATE HoroAnimationCookedAssets)
target_link_libraries(HoroNetworkProductHost PRIVATE HoroProjectSceneNavigationHostInternal)
target_link_libraries(HoroNetworkProductHost PRIVATE HoroSceneAiNavigationMotionInternal)
target_include_directories(HoroNetworkProductHost PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/horo-engine/composition/network)
target_link_libraries(HoroNetworkProductHost PUBLIC HoroEngine::NetworkRuntime HoroEngine::RuntimeScene
    HoroEngine::Physics HoroEngine::Runtime HoroEngine::GameplayModuleHost HoroEngine::GameplayLua
    HoroEngine::GameplayPhysicsIntegration HoroEngine::GameplayCharacterIntegration HoroEngine::GameplayNavigationIntegration HoroEngine::PrefabRuntime HoroEngine::NetworkDebuggerApplication
    HoroEngine::ProjectCollisionSettings HoroEngine::PlatformProjectReadFiles HoroEngine::SceneRuntimeConversion HoroEngine::AISceneIntegration)
target_link_libraries(HoroNetworkProductHost PUBLIC HoroScenePhysicsHost HoroEngine::WorldStreaming HoroMountedWorldHostInternal)
target_link_libraries(HoroNetworkProductHost PUBLIC HoroSceneDecisionQueriesInternal)
target_link_libraries(HoroNetworkProductHost PUBLIC HoroProjectScenePerceptionInternal HoroEngine::GameplayPerceptionIntegration)
target_link_libraries(HoroNetworkProductHost PUBLIC HoroEngine::AnimationSceneIntegration HoroAnimationHostIdentityInternal)
if(HORO_BUILD_NETWORK_GNS)
    target_sources(HoroNetworkProductHost PRIVATE horo-engine/composition/network/NetworkProductGnsSelection.cpp)
    target_link_libraries(HoroNetworkProductHost PRIVATE HoroEngine::NetworkTransportGNS HoroNetworkTransportGNSFactoryInternal)
endif()

# Explicit headset-free sample composition; normal terminal launches do not link it.
set(HORO_XR_SIMULATOR_WORKFLOW_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/xr_simulator_workflow_headers")
file(MAKE_DIRECTORY "${HORO_XR_SIMULATOR_WORKFLOW_HEADERS}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/horo-engine/composition/xr/SimulatorProjectWorkflow.h"
    "${HORO_XR_SIMULATOR_WORKFLOW_HEADERS}/SimulatorProjectWorkflow.h")
add_library(HoroXRSimulatorProjectWorkflow STATIC horo-engine/composition/xr/SimulatorProjectWorkflow.cpp)
target_compile_features(HoroXRSimulatorProjectWorkflow PUBLIC cxx_std_20)
target_include_directories(HoroXRSimulatorProjectWorkflow PUBLIC "${HORO_XR_SIMULATOR_WORKFLOW_HEADERS}")
target_link_libraries(HoroXRSimulatorProjectWorkflow
    PUBLIC HoroEngine::EditorXRSimulatorModel HoroEditorPlayXrHostInterface HoroEngine::RuntimeScene
    PRIVATE HoroNetworkProductHost HoroXRSimulatorPlayHost HoroXRSimulatorProjectArtifacts
        HoroEditorXrSceneInternal HoroEngine::Runtime HoroEngine::SceneSource HoroEngine::Input)
add_executable(HoroXRSimulatorSample horo-engine/tools/XRSimulatorSample.cpp)
target_compile_features(HoroXRSimulatorSample PRIVATE cxx_std_20)
target_link_libraries(HoroXRSimulatorSample PRIVATE HoroXRSimulatorProjectWorkflow)

add_library(HoroNativePrefabCookHost STATIC shared/prefab/NativePrefabCookComposition.cpp)
target_include_directories(HoroNativePrefabCookHost PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/shared/prefab")
target_compile_features(HoroNativePrefabCookHost PUBLIC cxx_std_20)
target_link_libraries(HoroNativePrefabCookHost PUBLIC HoroEngine::Assets
    PRIVATE HoroEngine::PrefabCookHost HoroEngine::ProjectAssetRegistrySource HoroEngine::PlatformProjectIo
        HoroEngine::Platform HoroEngine::ProjectMutationGuard HoroBuiltinAssetCookerHostInternal HoroEngine::DecisionCookHost
        HoroEngine::ProjectSettings)

add_library(HoroWorkspaceLiveCliInternal STATIC horo-engine/cli_host/WorkspaceLiveCli.cpp)
target_compile_features(HoroWorkspaceLiveCliInternal PUBLIC cxx_std_20)
set(workspace_cli_headers "${CMAKE_CURRENT_BINARY_DIR}/workspace_cli_headers")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/horo-engine/cli_host/WorkspaceLiveCli.h"
    "${workspace_cli_headers}/WorkspaceLiveCli.h")
target_include_directories(HoroWorkspaceLiveCliInternal PUBLIC "$<BUILD_INTERFACE:${workspace_cli_headers}>")
target_link_libraries(HoroWorkspaceLiveCliInternal PUBLIC HoroEngine::CliHost
    PRIVATE HoroWorkspaceLivePipeInternal HoroWorkspaceLiveProtocolInternal)

# The terminal/headless composition remains available without GUI or GPU targets.
add_executable(horo-engine
    horo-engine/main.cpp
    horo-engine/OpenXRPackageProbe.cpp
    horo-engine/cli_host/CliHost.cpp
    horo-engine/cli_host/CliHostProgressPump.cpp
    horo-engine/cli_host/CliHostErrorTranslation.cpp
    horo-engine/cli_host/CliHostInterrupts.cpp
    horo-engine/cli_host/PackageCliHost.cpp
    horo-engine/cli_host/NavigationCliHost.cpp
    horo-engine/cli_host/PlatformServicesCliHost.cpp
    horo-engine/cli_host/PrefabCliHost.cpp
    horo-engine/cli_host/CliHostCommands.cpp
    horo-engine/cli_host/McpServe.cpp
    horo-engine/cli_host/McpStdio.cpp
    horo-engine/NetworkProductLaunch.cpp
    horo-engine/NetworkProductLaunchOptions.cpp
)
target_sources(horo-engine PRIVATE
    horo-engine/cli_host/ExtensionScriptCliAuthentication.cpp
    horo-engine/cli_host/ExtensionScriptCliSnapshot.cpp
    horo-engine/cli_host/ExtensionScriptCliOptions.cpp
    horo-engine/cli_host/ExtensionScriptCliHost.cpp
    horo-engine/cli_host/ExtensionScriptCliCommand.cpp)
target_link_libraries(horo-engine PRIVATE HoroEngine::ExtensionLuaBindings HoroHostSignatureDocuments)
target_link_libraries(horo-engine PRIVATE HoroWorkspaceLiveCliInternal HoroWorkspaceLivePipeInternal nlohmann_json::nlohmann_json)
target_link_libraries(horo-engine PRIVATE HoroEngine::AnimationCookedAssets)
target_sources(horo-engine PRIVATE horo-engine/cli_host/ModuleScriptCliExecution.cpp)
target_link_libraries(horo-engine PRIVATE HoroScriptModuleHostInternal HoroModuleScriptPackageInternal)
target_compile_features(horo-engine PRIVATE cxx_std_20)
target_include_directories(horo-engine PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/shared/xr")

set(HORO_NETWORK_PRODUCT_PROFILE "Development" CACHE STRING "Runtime profile of the headless network product executable")
set_property(CACHE HORO_NETWORK_PRODUCT_PROFILE PROPERTY STRINGS Development Packaged)
if(NOT HORO_NETWORK_PRODUCT_PROFILE MATCHES "^(Development|Packaged)$")
    message(FATAL_ERROR "Unsupported HORO_NETWORK_PRODUCT_PROFILE: ${HORO_NETWORK_PRODUCT_PROFILE}")
endif()
set(_horo_network_product_packaged 0)
if(HORO_NETWORK_PRODUCT_PROFILE STREQUAL "Packaged")
    set(_horo_network_product_packaged 1)
endif()
set_property(TARGET horo-engine PROPERTY HORO_NETWORK_PRODUCT_PACKAGED ${_horo_network_product_packaged})
set_property(SOURCE horo-engine/NetworkProductLaunch.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    "HORO_NETWORK_PRODUCT_PACKAGED=${_horo_network_product_packaged}")

add_dependencies(horo-engine HoroSourceRevision)
set_property(SOURCE horo-engine/main.cpp horo-engine/NetworkProductLaunch.cpp
    APPEND PROPERTY INCLUDE_DIRECTORIES "${HORO_GENERATED_DIR}")

target_link_libraries(horo-engine PRIVATE HoroNativeNavigationBakeHost HoroNativePrefabCookHost HoroEngine::PrefabCookHost)
target_link_libraries(horo-engine PRIVATE HoroEngine::PlatformServicesAuthoring)
target_link_libraries(horo-engine PRIVATE HoroEngine::ProjectMutationGuard)

if(MINGW)
    target_link_options(horo-engine PRIVATE -municode)
endif()
target_compile_definitions(horo-engine PRIVATE
    HORO_ENGINE_VERSION_STRING="${PROJECT_VERSION}"
    HORO_BUILD_CONFIGURATION="$<CONFIG>"
    HORO_PRODUCT_HAS_GNS=$<BOOL:${HORO_BUILD_NETWORK_GNS}>
)
target_link_libraries(horo-engine PRIVATE HoroEngine::PlatformProjectIo HoroEngine::ProjectCollisionSettings HoroEngine::PlatformProjectReadFiles HoroEngine::PlatformImmutableFileStorage
    HoroEngine::Application HoroEngine::Extensions HoroHostModuleComposition
    HoroNetworkProductHost HoroPackageProjectHost HoroEngine::ProjectAssetRegistrySource HoroEngine::CliPackageAdapters HoroEngine::McpPackageAdapters
    HoroEngine::CliNavigationAdapters HoroEngine::McpNavigationAdapters HoroEngine::NavigationRecastDetour
    HoroEngine::Runtime
    HoroEngine::CliHost
    HoroEngine::McpController
    HoroEngine::Platform
)
if(HORO_BUILD_NETWORK_GNS)
    target_link_libraries(horo-engine PRIVATE HoroEngine::NetworkTransportGNS)
endif()
# Validate the actual transitive link graph, including configurations that build GUI peers.
function(horo_verify_terminal_link_boundary root)
    set(pending "${root}")
    set(visited)
    while(pending)
        list(POP_FRONT pending current)
        if(NOT TARGET "${current}" OR current IN_LIST visited)
            continue()
        endif()
        list(APPEND visited "${current}")
        if(current MATCHES "(HoroNetworkTransportNull|HoroNetworkChaosHarness|HoroGui|ImGui|HoroEditorViewport|HoroRender(OpenGL|Metal|Vulkan|D3D12)|HoroInputSdl|SDL|^HoroEditorServices$)")
            # The simulator extracts a CPU preview from the real Scene. Concrete
            # viewport/render backends and GUI peers remain forbidden for it too.
            if(NOT (current STREQUAL "HoroEditorViewportScene" AND "${ARGV1}" STREQUAL "ALLOW_CPU_SCENE_PREVIEW"))
                message(FATAL_ERROR "${root} headless link boundary reaches ${current}")
            endif()
        endif()
        get_target_property(alias "${current}" ALIASED_TARGET)
        if(alias)
            list(APPEND pending "${alias}")
        endif()
        foreach(property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
            get_target_property(links "${current}" "${property}")
            if(links)
                foreach(link IN LISTS links)
                    string(REGEX REPLACE "^\\$<LINK_ONLY:([^>]+)>$" "\\1" link "${link}")
                    if(TARGET "${link}")
                        list(APPEND pending "${link}")
                    endif()
                endforeach()
            endif()
        endforeach()
    endwhile()
endfunction()
horo_verify_terminal_link_boundary(horo-engine)
horo_verify_terminal_link_boundary(HoroXRSimulatorSample ALLOW_CPU_SCENE_PREVIEW)

install(TARGETS horo-engine RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT Game)

target_link_libraries(HoroNetworkProductHost PRIVATE HoroPhysicsStateProcessBindingInternal)
