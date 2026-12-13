cmake_minimum_required(VERSION 3.25)

set(HORO_ENGINE_VERSION "0.4.0")

project(HoroEngine VERSION ${HORO_ENGINE_VERSION} LANGUAGES CXX C)

include(cmake/HoroNinjaLinkPool.cmake)
include(cmake/HoroIsolatedBuildProfiles.cmake)
include(cmake/HoroFetchContentCache.cmake)
horo_lock_fetchcontent_cache()
if(HORO_ANDROID_PACKAGE_QUALIFICATION)
    include("${HORO_ISOLATED_BUILD_MODULE}")
    return()
endif()

# New project layout is being introduced incrementally. Legacy source is parked
# under deprecated/ as migration reference and is intentionally not part of target
# discovery.

include(GNUInstallDirs)
include(CTest)
include(CMakePackageConfigHelpers)

if(MSVC)
    # Source and narrow literals are UTF-8 independently of the Windows code page.
    add_compile_options(/FS "$<$<COMPILE_LANGUAGE:CXX>:/utf-8>")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

option(HORO_ENABLE_TELEMETRY "Compile Horo telemetry producer instrumentation" ON)
option(HORO_INSTALL_EDITOR_CORE_SDK "Enable the independent Editor Core SDK install component" ${HORO_EDITOR_CORE_ONLY})
if(HORO_ISOLATED_BUILD_MODULE)
    include(HoroIsolatedBuild)
    include("${HORO_ISOLATED_BUILD_MODULE}")
    return()
endif()

include(cmake/HoroSourceRevision.cmake)
horo_read_source_revision(HORO_SOURCE_REVISION "${CMAKE_CURRENT_SOURCE_DIR}")

set(HORO_GAMEPLAY_SDK_FINGERPRINT
    "horo-${HORO_ENGINE_VERSION}-gameplay-sdk34-${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}"
)
set(HORO_EXTENSION_SDK_VERSION "${HORO_ENGINE_VERSION}")
set(HORO_EXTENSION_ABI_MAJOR_VERSION 1)
set(HORO_EXTENSION_ABI_PUBLISHED_MINOR 8)
set(HORO_EXTENSION_ABI_MIN_HOST_MINOR 0)
set(HORO_EXTENSION_ABI_MAX_HOST_MAJOR_EXCLUSIVE 2)

option(HORO_BUILD_SAVE_REPOSITORY_STORAGE "Build the optional local save repository backends" OFF)
option(HORO_BUILD_EDITOR_GUI "Build the graphical HoroEditor bootstrap" ON)
option(HORO_EDITOR_LIVE_UI "Enable the local RCC++ development UI (Windows/MSVC or macOS/AppleClang Debug)" OFF)
option(HORO_EDITOR_INCREMENTAL_LINK "Incrementally link the Windows MSVC Debug Editor executable" OFF)
if(HORO_EDITOR_LIVE_UI AND NOT HORO_BUILD_EDITOR_GUI)
    message(FATAL_ERROR "HORO_EDITOR_LIVE_UI requires HORO_BUILD_EDITOR_GUI=ON")
endif()
if(HORO_EDITOR_LIVE_UI)
    # The development compiler bridge reads the host's exact compile definitions.
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
endif()
option(HORO_BUILD_INPUT_SDL3 "Build the SDL3 input adapter independently of the editor GUI" ${HORO_BUILD_EDITOR_GUI})
option(HORO_BUILD_RENDER_OPENGL "Build the OpenGL renderer backend" ${HORO_BUILD_EDITOR_GUI})
set(_HORO_BUILD_RENDER_METAL_DEFAULT OFF)
if(APPLE AND HORO_BUILD_EDITOR_GUI)
    set(_HORO_BUILD_RENDER_METAL_DEFAULT ON)
endif()
option(HORO_BUILD_RENDER_METAL "Build the Metal renderer backend" ${_HORO_BUILD_RENDER_METAL_DEFAULT})
option(HORO_BUILD_RENDER_VULKAN "Build the Vulkan renderer backend" OFF)
option(HORO_BUILD_RENDER_VULKAN_ANDROID "Build the Android Vulkan presentation backend and host-test protocol" OFF)
option(HORO_ENABLE_GPU_SMOKE_TESTS "Register tests that require a display server and hardware graphics context" OFF)
option(HORO_ENABLE_IMGUI_UI_TESTS "Build headless Dear ImGui UI automation tests" OFF)
option(HORO_BUILD_EXAMPLES "Build SDK and extension examples" ${BUILD_TESTING})
option(HORO_BUILD_PHYSICS_NATIVE "Build the private CanonicalV1 Physics solver" ON)
if(HORO_BUILD_PHYSICS_NATIVE)
    # Snapshot compatibility consumes the actual Physics and solver compile recipes.
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
endif()
option(HORO_BUILD_NAVIGATION_RECAST_DETOUR "Build the default grounded navigation query provider" ON)
option(HORO_BUILD_AUDIO_SDL3 "Build the SDL3 portability/reference audio backend" ${HORO_BUILD_EDITOR_GUI})
option(HORO_BUILD_AUDIO_PIPEWIRE "Build the native Linux PipeWire output backend" OFF)
option(HORO_ENABLE_PIPEWIRE_DAEMON_TESTS "Run the private PipeWire daemon restart contract" OFF)
if(HORO_BUILD_AUDIO_PIPEWIRE AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "HORO_BUILD_AUDIO_PIPEWIRE requires a Linux target")
endif()
option(HORO_BUILD_NETWORK_GNS "Build the optional production GameNetworkingSockets transport" OFF)
option(HORO_BUILD_XR_OPENXR "Build the optional privately dispatched OpenXR session backend" OFF)
option(HORO_BUILD_XR_META_QUEST "Include the Meta Quest feature provider when OpenXR is built" ON)

if(HORO_ENABLE_IMGUI_UI_TESTS AND NOT BUILD_TESTING)
    message(FATAL_ERROR "HORO_ENABLE_IMGUI_UI_TESTS requires BUILD_TESTING=ON")
endif()

if(HORO_ENABLE_IMGUI_UI_TESTS AND NOT HORO_BUILD_EDITOR_GUI)
    message(FATAL_ERROR "HORO_ENABLE_IMGUI_UI_TESTS requires HORO_BUILD_EDITOR_GUI=ON")
endif()

if(HORO_BUILD_EDITOR_GUI AND NOT HORO_BUILD_INPUT_SDL3)
    message(FATAL_ERROR "HORO_BUILD_EDITOR_GUI requires HORO_BUILD_INPUT_SDL3=ON")
endif()

if(HORO_BUILD_RENDER_METAL AND NOT APPLE)
    message(FATAL_ERROR "HORO_BUILD_RENDER_METAL is supported only on Apple platforms")
endif()

if(HORO_BUILD_RENDER_VULKAN AND NOT (WIN32 OR (UNIX AND NOT APPLE)))
    message(FATAL_ERROR "HORO_BUILD_RENDER_VULKAN is supported only on native Windows and Linux platforms")
endif()

# Build composition admits concrete peers; selected-host runtime availability is a separate gate.
if(HORO_BUILD_EDITOR_GUI AND NOT HORO_BUILD_RENDER_OPENGL AND NOT HORO_BUILD_RENDER_METAL AND NOT HORO_BUILD_RENDER_VULKAN)
    message(FATAL_ERROR "The editor GUI composition requires at least one interactive renderer")
endif()

include(Dependencies)
include(GenerateBuildInfo)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
include(HoroGameplayModule)
include(HoroExtensionSdk)
include(GenerateProjectMigrations)
include(GenerateProjectCompatibility)
include(HoroTargetBoundaries)
include(HoroDependencyDirection)

horo_configure_extension_sdk(STAGED_TOOLS horo-extension-validate horo-extension-conformance horo-package)
horo_configure_source_revision()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/CMakeLists.txt")
    add_subdirectory(src)
    if(TARGET HoroPlatformAndroidWindow)
        add_subdirectory(apps/android-package-qualification)
    endif()
endif()

set(HORO_GAMEPLAY_SDK_PACKAGE_DIR "${CMAKE_BINARY_DIR}/sdk/gameplay" CACHE INTERNAL
    "Build-tree CMake package used by project gameplay modules")
file(MAKE_DIRECTORY "${HORO_GAMEPLAY_SDK_PACKAGE_DIR}")
set_target_properties(HoroSecurityEnvelope PROPERTIES EXPORT_NAME SecurityEnvelope)
set_target_properties(HoroNetworkApi PROPERTIES EXPORT_NAME NetworkApi POSITION_INDEPENDENT_CODE ON)
set_target_properties(HoroNetworkProjectPolicy PROPERTIES EXPORT_NAME NetworkProjectPolicy POSITION_INDEPENDENT_CODE ON)
set_target_properties(HoroSaveApi PROPERTIES EXPORT_NAME SaveApi POSITION_INDEPENDENT_CODE ON)
set_target_properties(HoroSaveSceneContracts PROPERTIES POSITION_INDEPENDENT_CODE ON)
set_target_properties(HoroGameplaySceneContracts PROPERTIES EXPORT_NAME GameplaySceneContracts POSITION_INDEPENDENT_CODE ON)
set_target_properties(HoroGameplayApi PROPERTIES EXPORT_NAME GameplayApi POSITION_INDEPENDENT_CODE ON)
set_target_properties(HoroGameplayBuildFingerprint PROPERTIES EXPORT_NAME GameplayBuildFingerprint POSITION_INDEPENDENT_CODE ON)
set_target_properties(HoroAI PROPERTIES EXPORT_NAME AI POSITION_INDEPENDENT_CODE ON)
set_target_properties(HoroVisualAccessibility PROPERTIES EXPORT_NAME VisualAccessibility POSITION_INDEPENDENT_CODE ON)
set_target_properties(HoroCaptionTransport PROPERTIES EXPORT_NAME CaptionTransport)
set_target_properties(HoroGameplayAccessibility PROPERTIES EXPORT_NAME GameplayAccessibility POSITION_INDEPENDENT_CODE ON)
export(TARGETS HoroFoundation HoroFoundationCore HoroSecurityEnvelope HoroNetworkApi HoroNetworkProjectPolicy HoroNetworkPreviewPreferences
       HoroSaveApi HoroSaveSceneContracts HoroGameplayApi
       HoroGameplayAuthoringModel HoroGameplayTypeIdentity HoroGameplaySceneContracts HoroAI HoroAISceneModel
       HoroVisualAccessibility HoroGameplayAccessibility HoroCaptionTransport HoroGameplayBuildFingerprint
       NAMESPACE HoroEngine::
       FILE "${HORO_GAMEPLAY_SDK_PACKAGE_DIR}/HoroEngineGameplayTargets.cmake")
# Physics is an explicit SDK component. The minimal gameplay export remains solver-free;
# opting in exports the reviewed private static-link closure, never repository-wide includes.
set(HORO_GAMEPLAY_COMMON_SDK_TARGETS HoroSceneIdentity HoroAssetIdentity HoroAssetSourceTypes HoroAssetSourcePublication
    HoroAssetRegistrySnapshot HoroAssetCatalog HoroAssetRuntime
    HoroAssetCore HoroAssetCookInputs HoroAssetCookResultTypes HoroAssets HoroAssetImporterCatalog HoroAssetImportMetadata
    HoroAssetCookCache HoroAssetPreviewContract HoroAssetPreviewService HoroAssetImportOperations HoroBuiltinMeshImporters
    HoroRuntimeFrame HoroRuntime HoroSaveCanonicalData HoroSaveCatalog
    HoroThirdPartyUfbx miniz utf8proc nlohmann_json)
set(HORO_GAMEPLAY_PHYSICS_SDK_TARGETS HoroGameplayPhysicsIntegration HoroGameplayCharacterIntegration
    HoroPhysics HoroPhysicsCollision HoroPhysicsModel HoroPhysicsAuthoring HoroPhysicsDiagnostics)
set(HORO_GAMEPLAY_UI_SDK_TARGETS
    HoroRuntimeUi HoroRuntimeUiCore HoroUiPaintResources HoroUiGlyphResources HoroUiSceneContracts HoroUiAccessibilityTypes
    harfbuzz HoroThirdPartyUnicode)
set(HORO_GAMEPLAY_VFX_SDK_TARGETS
    HoroGameplayVfxIntegration HoroVfxApi HoroVfxSceneContracts HoroVfxSimulationData HoroVfxFrameContracts
    HoroRenderApi HoroRenderSurface HoroRenderResourceIdentity HoroRenderLightTypes HoroRenderSceneData HoroShaderContracts HoroRenderGraphData
    HoroRenderMaterialData HoroVfxRenderData HoroMeshData)
set_target_properties(HoroRuntimeUi PROPERTIES EXPORT_NAME RuntimeUi)
set_target_properties(HoroRuntimeUiCore PROPERTIES EXPORT_NAME RuntimeUiCore)
set_target_properties(HoroUiAccessibilityTypes PROPERTIES EXPORT_NAME UiAccessibilityTypes)
set_target_properties(HoroThirdPartyUnicode PROPERTIES EXPORT_NAME ThirdPartyUnicode)
if(TARGET Jolt)
    list(APPEND HORO_GAMEPLAY_PHYSICS_SDK_TARGETS Jolt)
endif()
set_target_properties(HoroGameplayPhysicsIntegration PROPERTIES EXPORT_NAME GameplayPhysicsIntegration)
set_target_properties(HoroGameplayCharacterIntegration PROPERTIES EXPORT_NAME GameplayCharacterIntegration)
set_target_properties(HoroPhysics PROPERTIES EXPORT_NAME Physics)
set_target_properties(HoroAssets PROPERTIES EXPORT_NAME Assets)
set_target_properties(HoroAssetCore PROPERTIES EXPORT_NAME AssetCore)
set_target_properties(HoroAssetRuntime PROPERTIES EXPORT_NAME AssetRuntime)
set_target_properties(HoroRuntime PROPERTIES EXPORT_NAME Runtime)
set_target_properties(HoroRuntimeFrame PROPERTIES EXPORT_NAME RuntimeFrame)
set_target_properties(HoroSaveCanonicalData PROPERTIES EXPORT_NAME SaveCanonicalData)
set_target_properties(HoroSaveCatalog PROPERTIES EXPORT_NAME SaveCatalog)
set_target_properties(HoroRuntimeConsole PROPERTIES EXPORT_NAME RuntimeConsole POSITION_INDEPENDENT_CODE ON)
set_target_properties(HoroGameplayVfxIntegration PROPERTIES EXPORT_NAME GameplayVfxIntegration)
set_target_properties(HoroVfxApi PROPERTIES EXPORT_NAME VfxApi)
set_target_properties(HoroVfxFrameContracts PROPERTIES EXPORT_NAME VfxFrameContracts)
set_target_properties(HoroVfxSceneContracts PROPERTIES EXPORT_NAME VfxSceneContracts)
set_target_properties(HoroVfxSimulationData PROPERTIES EXPORT_NAME VfxSimulationData)
set_target_properties(HoroRenderApi PROPERTIES EXPORT_NAME RenderApi)
set_target_properties(HoroRenderSurface PROPERTIES EXPORT_NAME RenderSurface)
set_target_properties(HoroRenderSceneData PROPERTIES EXPORT_NAME RenderSceneData)
set_target_properties(HoroShaderContracts PROPERTIES EXPORT_NAME ShaderContracts)
set_target_properties(HoroRenderGraphData PROPERTIES EXPORT_NAME RenderGraphData)
set_target_properties(HoroRenderMaterialData PROPERTIES EXPORT_NAME RenderMaterialData)
set_target_properties(HoroVfxRenderData PROPERTIES EXPORT_NAME VfxRenderData)
foreach(target IN LISTS HORO_GAMEPLAY_PHYSICS_SDK_TARGETS HORO_GAMEPLAY_COMMON_SDK_TARGETS HORO_GAMEPLAY_UI_SDK_TARGETS HORO_GAMEPLAY_VFX_SDK_TARGETS)
    get_target_property(target_type ${target} TYPE)
    if(target_type STREQUAL "STATIC_LIBRARY")
        set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    endif()
endforeach()
# Native prefab gameplay fixtures link the Scene runtime closure into a module.
# Keep this host-only link closure independent from the exported Physics SDK.
foreach(target HoroPrefabRuntime HoroPrefab HoroRuntimeScene HoroRuntimeSceneService HoroRuntimeSceneCore HoroSceneModel HoroPrimitiveMesh HoroSceneAuthoring HoroAnimationApi
        HoroRuntimeSceneDefinition HoroAnimationSceneModel HoroGameplayAiIntegration HoroAISceneIntegration
        HoroRuntimeUi HoroAudioApi HoroAudioSceneModel HoroVfxApi HoroAI HoroNavigationApi HoroRenderApi harfbuzz)
    get_target_property(target_type ${target} TYPE)
    if(target_type STREQUAL "STATIC_LIBRARY")
        set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    endif()
endforeach()
export(TARGETS ${HORO_GAMEPLAY_COMMON_SDK_TARGETS}
       NAMESPACE HoroEngine::
       FILE "${HORO_GAMEPLAY_SDK_PACKAGE_DIR}/HoroEngineGameplayCommonTargets.cmake")
export(TARGETS ${HORO_GAMEPLAY_UI_SDK_TARGETS}
       NAMESPACE HoroEngine::
       FILE "${HORO_GAMEPLAY_SDK_PACKAGE_DIR}/HoroEngineGameplayRuntimeUiTargets.cmake")
set_target_properties(HoroGameplayAnimationApi PROPERTIES EXPORT_NAME GameplayAnimationApi)
export(TARGETS HoroAnimationSceneModel HoroAnimationApi HoroGameplayAnimationApi
       NAMESPACE HoroEngine::
       FILE "${HORO_GAMEPLAY_SDK_PACKAGE_DIR}/HoroEngineGameplayAnimationTargets.cmake")
export(TARGETS HoroRuntimeConsole
       NAMESPACE HoroEngine::
       FILE "${HORO_GAMEPLAY_SDK_PACKAGE_DIR}/HoroEngineGameplayRuntimeConsoleTargets.cmake")
export(TARGETS ${HORO_GAMEPLAY_PHYSICS_SDK_TARGETS}
       NAMESPACE HoroEngine::
       FILE "${HORO_GAMEPLAY_SDK_PACKAGE_DIR}/HoroEngineGameplayPhysicsTargets.cmake")
foreach(target HoroNavigationApi HoroNavigationBakeJobs HoroNavigationRuntime HoroGameplayNavigationIntegration)
    set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON)
endforeach()
set_target_properties(HoroNavigationApi PROPERTIES EXPORT_NAME NavigationApi)
set_target_properties(HoroNavigationBakeJobs PROPERTIES EXPORT_NAME NavigationBakeJobs)
set_target_properties(HoroNavigationRuntime PROPERTIES EXPORT_NAME NavigationRuntime)
set_target_properties(HoroGameplayNavigationIntegration PROPERTIES EXPORT_NAME GameplayNavigationIntegration)
export(TARGETS HoroNavigationSceneModel HoroNavigationAuthoringModel HoroNavigationApi HoroNavigationBakeJobs HoroNavigationRuntime
               HoroGameplayNavigationIntegration
       NAMESPACE HoroEngine::
       FILE "${HORO_GAMEPLAY_SDK_PACKAGE_DIR}/HoroEngineGameplayNavigationTargets.cmake")
# VFX is an explicit neutral SDK component; Scene/cinematic host services stay private.
export(TARGETS ${HORO_GAMEPLAY_VFX_SDK_TARGETS}
       NAMESPACE HoroEngine::
       FILE "${HORO_GAMEPLAY_SDK_PACKAGE_DIR}/HoroEngineGameplayVfxTargets.cmake")
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/HoroEngineGameplayConfig.cmake.in"
    "${HORO_GAMEPLAY_SDK_PACKAGE_DIR}/HoroEngineGameplayConfig.cmake"
    INSTALL_DESTINATION "."
    NO_SET_AND_CHECK_MACRO
    NO_CHECK_REQUIRED_COMPONENTS_MACRO)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/HoroGameplayModule.cmake"
               "${HORO_GAMEPLAY_SDK_PACKAGE_DIR}/HoroGameplayModule.cmake" COPYONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/WriteGameplayModuleManifest.cmake"
               "${HORO_GAMEPLAY_SDK_PACKAGE_DIR}/WriteGameplayModuleManifest.cmake" COPYONLY)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/scripts/project.py"
               "${HORO_GAMEPLAY_SDK_PACKAGE_DIR}/project.py" COPYONLY)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/apps/CMakeLists.txt")
    add_subdirectory(apps)
endif()

include(HoroNetworkChaosBoundary)
horo_verify_network_chaos_boundary(horo-engine)
horo_verify_network_chaos_boundary(HoroEditor)
horo_verify_network_chaos_release_inventory()

# Validate only production targets. Tests and examples consume production
# contracts but are not layers in the shipped module graph.
include(HoroDependencyPolicy)
horo_collect_directory_targets(HORO_DEPENDENCY_POLICY_TARGETS
    "${CMAKE_CURRENT_SOURCE_DIR}/apps")
get_property(HORO_DEPENDENCY_POLICY_LIBRARY_TARGETS GLOBAL PROPERTY HORO_HEADER_BOUNDARY_TARGETS)
list(APPEND HORO_DEPENDENCY_POLICY_TARGETS ${HORO_DEPENDENCY_POLICY_LIBRARY_TARGETS})
horo_verify_dependency_direction(TARGETS ${HORO_DEPENDENCY_POLICY_TARGETS})
include(HoroCliHeadlessPolicy)
horo_verify_cli_headless_dependencies(horo-engine)
horo_verify_cli_headless_dependencies(horopak)
horo_configure_host_protocol_build()
if(TARGET HoroEditorDesignSystem)
    include(HoroEditorWidgetsBoundary)
    horo_configure_editor_widgets_build()
endif()
if(TARGET HoroEditorGameplayBehaviorModalInternal)
    include(HoroEditorModalBoundary)
    horo_configure_editor_modals_build()
endif()
if(TARGET HoroEditorGlobalDockChromeInternal)
    include(HoroEditorDockBoundary)
    horo_configure_editor_dock_build()
endif()
include(HoroEditorSceneDocumentBoundary)
horo_configure_editor_core_build()
horo_verify_editor_prefab_authoring_boundaries()
horo_verify_editor_play_host_boundary()
horo_verify_editor_render_extraction_boundary()

horo_verify_isolated_links(HoroProjectCompatibility HoroProjectVersion HoroFoundation nlohmann_json)
horo_verify_isolated_links(HoroNetworkProjectPolicy HoroNetworkPreviewPreferences HoroFoundation)
horo_verify_isolated_links(HoroPlatformAccessibility HoroFoundation)
foreach(root HoroEditorProjectMetadataInternal HoroEditorRecentProjects HoroEditorWelcome HoroProjectSettings
        HoroPlatformServicesAuthoring HoroProjectMigrationCore HoroProjectMigrations HoroEditorProjectOpen HoroEditorProjectCreation
        HoroNavigationBakeAutomation HoroDecisionCookHost)
    horo_collect_linked_targets(project_dependencies "${root}")
    foreach(target HoroApplication HoroReleaseBuild HoroReleaseVerification HoroSecurity mbedcrypto)
        if(target IN_LIST project_dependencies)
            message(FATAL_ERROR "${root} reaches ${target}. Use the project's compatibility or migration target.")
        endif()
    endforeach()
endforeach()

foreach(root HoroProjectMigrations HoroEditorProjectOpen HoroNavigationBakeService HoroNavigationBakeAutomation
        HoroWorldCookIntegration HoroWorldBakeApplication HoroUiStyleWorkspaceApplication
        HoroAudioCook HoroAnimationAssetCook HoroDecisionCookHost HoroUiTemplateHost HoroPrefabCookHost
        HoroProjectPhysicsCapture HoroNativePrefabCookHost HoroScenePhysicsHost HoroMountedWorldHostInternal)
    if(NOT TARGET "${root}")
        continue()
    endif()
    horo_collect_linked_targets(asset_tool_dependencies "${root}")
    foreach(target HoroAssets HoroAssetImporterCatalog HoroAssetImportOperations HoroBuiltinMeshImporters HoroThirdPartyUfbx)
        if(target IN_LIST asset_tool_dependencies)
            message(FATAL_ERROR "${root} reaches ${target}. Link the specific asset catalog or cook target.")
        endif()
    endforeach()
endforeach()

foreach(root HoroAssetImportMetadata HoroAssetImportOperations HoroAssetPreviewService HoroProjectAssetImportApplication
        HoroEditorContentBrowserModelInternal HoroEditorAssetImportModal
        HoroEditorTerrainAssetFormatInternal HoroEditorTerrainDocumentHostInternal)
    if(NOT TARGET "${root}")
        continue()
    endif()
    horo_collect_linked_targets(asset_source_dependencies "${root}")
    foreach(target HoroAssets HoroAssetCore HoroBuiltinMeshImporters HoroThirdPartyUfbx)
        if(target IN_LIST asset_source_dependencies)
            message(FATAL_ERROR "${root} reaches ${target}. Keep source tooling independent of cooking and built-in importers.")
        endif()
    endforeach()
endforeach()

foreach(root HoroTerrainAuthoringApplication HoroBuiltinAssetCookerHostInternal)
    horo_collect_linked_targets(cook_dependencies "${root}")
    if(HoroBuiltinMeshImporters IN_LIST cook_dependencies)
        message(FATAL_ERROR "${root} reaches built-in mesh importers. Link the cook service directly.")
    endif()
endforeach()

foreach(root HoroProjectPhysicsCapture HoroPhysicsTriggerVolumeHost)
    horo_collect_linked_targets(trigger_capture_dependencies "${root}")
    foreach(target HoroPhysics HoroPhysicsSceneIntegration HoroRuntimeScene HoroRuntime Jolt)
        if(target IN_LIST trigger_capture_dependencies)
            message(FATAL_ERROR "${root} reaches ${target}. Compose the physics runtime at the application host.")
        endif()
    endforeach()
endforeach()

foreach(root HoroProjectNetworkSettings HoroProjectMigrations HoroEditorProjectOpen)
    horo_collect_linked_targets(project_policy_dependencies "${root}")
    foreach(target HoroProjectSettings HoroProjectAiSettings HoroAI HoroAISceneIntegration HoroNetworkApi HoroNetworkRuntime HoroRuntimeScene)
        if(target IN_LIST project_policy_dependencies)
            message(FATAL_ERROR "${root} reaches ${target}. Use the project's network and navigation settings contracts.")
        endif()
    endforeach()
endforeach()
horo_collect_linked_targets(project_ai_policy_dependencies HoroProjectAiSettings)
if(HoroNetworkApi IN_LIST project_ai_policy_dependencies OR HoroNetworkProjectPolicy IN_LIST project_ai_policy_dependencies
        OR HoroNavigationProjectSettings IN_LIST project_ai_policy_dependencies)
    message(FATAL_ERROR "HoroProjectAiSettings reaches an unrelated project settings contract.")
endif()

foreach(root HoroRuntimeUiCore HoroUiCanvasSourceHostInternal HoroUiInspectorInternal HoroUiStyleWorkspaceApplication
        HoroUiTemplateInstances HoroUiAnimationRuntimeIntegration HoroUiAnimationIntegrationInternal
        HoroRuntimeUiInput HoroGameplayRuntime HoroGameplayModuleHost HoroGameplayLua
        HoroNpcDialogueScenePresentationInternal HoroNetworkProductHost)
    if(NOT TARGET "${root}")
        continue()
    endif()
    horo_collect_linked_targets(ui_dependencies "${root}")
    foreach(target HoroRuntimeUi HoroThirdPartyUnicode harfbuzz)
        if(target IN_LIST ui_dependencies)
            message(FATAL_ERROR "${root} reaches optional text shaping target ${target}")
        endif()
    endforeach()
endforeach()

horo_collect_linked_targets(render_ui_dependencies HoroRenderFrontend)
foreach(target HoroRuntimeUiCore HoroRuntimeUi HoroThirdPartyUnicode)
    if(target IN_LIST render_ui_dependencies)
        message(FATAL_ERROR "RenderFrontend reaches UI authoring or text producer target ${target}. Use the paint or glyph resource target.")
    endif()
endforeach()

if(TARGET HoroGui)
    horo_collect_linked_targets(editor_gui_dependencies HoroGui)
    if(HoroEditorServices IN_LIST editor_gui_dependencies)
        message(FATAL_ERROR "HoroGui reaches the full EditorServices composition. Link the owning feature directly.")
    endif()
    foreach(root HoroGuiScreenHost HoroEditorStartupScreens HoroEditorAssetImportModal
            HoroEditorTerrainViewportGeometryInternal HoroEditorTerrainViewportToolInternal)
        horo_collect_linked_targets(editor_screen_dependencies "${root}")
        foreach(target HoroGui HoroEditorServices HoroEditorPlaySessionInternal HoroEditorPlaySaveRetirementInternal
                HoroRuntime HoroRuntimeScene HoroRenderApi HoroEditorScreenProductAdaptersInternal)
            if(target IN_LIST editor_screen_dependencies)
                message(FATAL_ERROR "${root} reaches ${target}. Bind product services at application composition.")
            endif()
        endforeach()
    endforeach()
endif()

horo_collect_linked_targets(language_tools_dependencies HoroEditorLanguageToolsInternal)
foreach(target HoroEditorServices HoroGui HoroRenderApi HoroGameplayBuild HoroGameplayBuildInputs HoroPlatform HoroSecurity
        HoroGameplayRuntime HoroScriptModuleHost HoroLuaScriptModuleRuntime HoroJavaScriptModuleRuntime)
    if(target IN_LIST language_tools_dependencies)
        message(FATAL_ERROR "Editor language tools reach ${target}. Link the process or build-request contract.")
    endif()
endforeach()

horo_collect_linked_targets(script_authoring_dependencies HoroEditorScriptAuthoringInternal)
foreach(target HoroExtensions HoroScriptModuleHost HoroScriptModuleRuntime
        HoroEditorLanguageToolsInternal HoroEditorLanguageProtocolInternal HoroPlatformProcess
        HoroLuaScriptModuleRuntime HoroJavaScriptModuleRuntime HoroThirdPartyQuickJS)
    if(target IN_LIST script_authoring_dependencies)
        message(FATAL_ERROR "Editor script authoring reaches ${target}. Link the script metadata or language result contract.")
    endif()
endforeach()

foreach(target HoroPlatformFileStorage HoroPlatformProcess)
    horo_collect_linked_targets(platform_capability_dependencies "${target}")
    if(HoroPlatform IN_LIST platform_capability_dependencies OR HoroSecurity IN_LIST platform_capability_dependencies)
        message(FATAL_ERROR "${target} reaches full Platform or Security. Compose these capabilities in the host.")
    endif()
endforeach()

foreach(target HoroEditorCollisionSettings HoroEditorNativeAssetRegistrySource)
    horo_collect_linked_targets(collision_editor_dependencies "${target}")
    if(HoroEditorServices IN_LIST collision_editor_dependencies OR HoroGui IN_LIST collision_editor_dependencies
            OR HoroAssets IN_LIST collision_editor_dependencies OR HoroRenderApi IN_LIST collision_editor_dependencies
            OR HoroRuntimeScene IN_LIST collision_editor_dependencies OR HoroRuntimeSceneService IN_LIST collision_editor_dependencies
            OR HoroRuntimeSceneCore IN_LIST collision_editor_dependencies
            OR HoroSceneRuntimeConversion IN_LIST collision_editor_dependencies)
        message(FATAL_ERROR "${target} reaches Editor composition, asset cooking, the renderer, or scene runtime. Link the authoring contract.")
    endif()
endforeach()

foreach(target HoroRuntimeSceneCore HoroAudioSceneExtraction HoroCameraRuntime HoroSceneRenderExtraction
        HoroAISceneIntegration HoroNavigationSceneIntegration)
    horo_collect_linked_targets(scene_core_dependencies "${target}")
    if(HoroRuntime IN_LIST scene_core_dependencies OR HoroRuntimeScene IN_LIST scene_core_dependencies
            OR HoroRuntimeSceneService IN_LIST scene_core_dependencies)
        message(FATAL_ERROR "${target} reaches Save storage or Scene service publication.")
    endif()
endforeach()

foreach(target HoroSceneSource HoroRuntimeSceneDefinition HoroPrefabComponentProjection HoroPrefabSceneExpansion
        HoroSceneRuntimeConversion HoroSceneCook HoroEditorNavigationInspectorSessionInternal)
    if(TARGET "${target}")
        horo_collect_linked_targets(scene_definition_dependencies "${target}")
        foreach(runtime_target HoroRuntimeSceneCore HoroRuntimeSceneService HoroRuntimeScene HoroRuntime HoroRuntimeFrame
                HoroSaveCanonicalData HoroRenderSurface HoroAnimationApi)
            if(runtime_target IN_LIST scene_definition_dependencies)
                message(FATAL_ERROR "${target} reaches ${runtime_target}. Link Scene definition and authoring targets.")
            endif()
        endforeach()
    endif()
endforeach()

foreach(target HoroRuntimeSceneService HoroPrefabRuntime HoroSceneCellPayload)
    horo_collect_linked_targets(scene_service_dependencies "${target}")
    if(HoroRuntimeScene IN_LIST scene_service_dependencies OR HoroRuntime IN_LIST scene_service_dependencies)
        message(FATAL_ERROR "${target} reaches Save implementation. Link Save through the owning integration target.")
    endif()
endforeach()

foreach(target HoroVfxApi HoroRuntimeSceneService HoroRuntimeScene)
    horo_collect_linked_targets(scene_render_dependencies "${target}")
    if(HoroRenderApi IN_LIST scene_render_dependencies)
        message(FATAL_ERROR "${target} reaches native backend contracts. Link the VFX scene data contract.")
    endif()
endforeach()

foreach(target HoroRuntimeSceneCore HoroRuntimeSceneService)
    horo_collect_linked_targets(scene_dependencies "${target}")
    foreach(implementation HoroAnimationApi HoroNavigationAuthoringModel HoroPhysicsAuthoring HoroSaveApi HoroSaveCanonicalData
            HoroVfxApi HoroVfxRenderData HoroRenderGraphData HoroRenderMaterialData HoroRenderSurface HoroShaderContracts)
        if(implementation IN_LIST scene_dependencies)
            message(FATAL_ERROR "${target} reaches ${implementation}. Link the Scene-facing model contract.")
        endif()
    endforeach()
endforeach()

foreach(target HoroShaderCompilation HoroShaderBuild HoroShaderHotReload)
    horo_collect_linked_targets(shader_dependencies "${target}")
    if(HoroRenderApi IN_LIST shader_dependencies)
        message(FATAL_ERROR "${target} reaches the renderer API. Compose renderer-specific shader profiles in the host.")
    endif()
endforeach()

# Runtime consumers may load cooked assets without compiling source importers.
foreach(target HoroRuntimeUi HoroUiTemplateGraph HoroPhysics HoroWorldStreaming HoroRuntimeSceneService HoroRuntimeScene
        HoroNetworkRuntime HoroAnimationCookedAssets HoroGameplayVfxIntegration HoroNavigationAssetSceneIntegration
        HoroEditorRenderExtraction HoroNavigationContentAdmission)
    horo_collect_linked_targets(asset_dependencies "${target}")
    if(HoroAssetCore IN_LIST asset_dependencies OR HoroAssets IN_LIST asset_dependencies OR HoroThirdPartyUfbx IN_LIST asset_dependencies)
        message(FATAL_ERROR "${target} reaches asset cook or import tooling. Link the runtime or identity contract.")
    endif()
endforeach()

foreach(target HoroReleaseVerification HoroReleaseBuild HoroNavigationContentAdmission)
    horo_collect_linked_targets(release_dependencies "${target}")
    if(HoroApplication IN_LIST release_dependencies OR HoroSecurity IN_LIST release_dependencies)
        message(FATAL_ERROR "${target} reaches application or concrete security implementation. Compose that policy in the host.")
    endif()
endforeach()

horo_collect_linked_targets(extension_host_dependencies HoroExtensions)
_horo_canonical_target(extension_https_client CURL::libcurl)
foreach(target HoroExtensionMarketplace "${extension_https_client}" miniz)
    if(target IN_LIST extension_host_dependencies)
        message(FATAL_ERROR "The extension host reaches marketplace dependency ${target}. Compose the marketplace in the application.")
    endif()
endforeach()

if(HoroPlatform IN_LIST extension_host_dependencies OR HoroPlatformProcess IN_LIST extension_host_dependencies)
    message(FATAL_ERROR "The extension host reaches platform composition or the native process runner. Link the loader and process contract.")
endif()

if(HoroAssets IN_LIST extension_host_dependencies OR HoroAssetCore IN_LIST extension_host_dependencies
        OR HoroThirdPartyUfbx IN_LIST extension_host_dependencies)
    message(FATAL_ERROR "The extension host reaches built-in asset import or cook execution. Link the contribution contracts.")
endif()

_horo_canonical_target(artifact_crypto_provider MbedTLS::mbedcrypto)
foreach(root HoroPlatform HoroExtensions)
    horo_collect_linked_targets(provider_dependencies "${root}")
    if(HoroSecurity IN_LIST provider_dependencies OR "${artifact_crypto_provider}" IN_LIST provider_dependencies)
        message(FATAL_ERROR "${root} reaches the concrete signature provider. Compose the provider in the application.")
    endif()
endforeach()

foreach(target HoroReleaseProcess HoroReleaseService HoroReleaseGitHub HoroReleaseManifestSignatureHostInternal
        HoroUpdateManifest HoroUpdateDownload)
    horo_collect_linked_targets(release_dependencies "${target}")
    if(HoroApplication IN_LIST release_dependencies)
        message(FATAL_ERROR "${target} reaches project application services. Link the required Release target.")
    endif()
endforeach()

if(HORO_BUILD_EXAMPLES AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/examples/CMakeLists.txt")
    add_subdirectory(examples)
endif()

if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
    add_subdirectory(tests)
endif()
