if(MSVC AND CMAKE_GENERATOR MATCHES "^Ninja")
    # Staged public-header paths can exceed the Windows process command-line limit.
    set(CMAKE_NINJA_FORCE_RESPONSE_FILE ON)
endif()

if(ANDROID AND HORO_ANDROID_PACKAGE_QUALIFICATION AND HORO_ANDROID_QUALIFICATION_OPENXR_RENDERER_SESSION)
    # The reduced package already owns Foundation, renderer API and native backend targets.
    foreach(fragment IN LISTS horo_render_frontend_fragments)
        include("${fragment}")
    endforeach()
    include(runtime/xr/openxr/vulkan/SwapchainTargets.cmake)
    if(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
        include(foundation/time/DurationTargets.cmake)
        include(cmake/RuntimeFrameTargets.cmake)
    endif()
    return()
endif()

include(cmake/FoundationTargets.cmake)
if(HORO_ISOLATED_BUILD_MODULE)
    foreach(fragment IN LISTS HORO_ISOLATED_SOURCE_FRAGMENTS)
        include("${fragment}")
    endforeach()
    horo_add_public_header_inventory_check("${PROJECT_SOURCE_DIR}/cmake/HoroPublicHeaderOwnership.cmake")
    include(HoroPublicHeaderOwnership)
    return()
endif()

include(cmake/AuthoringCommonTargets.cmake)
include(cmake/SequenceTargets.cmake)
include(cmake/SceneAuthoringTargets.cmake)
include(scene/source/PrefabProjectionTargets.cmake)
include(editor/core/Targets.cmake)

include(cmake/InputPresentationTargets.cmake)
include(cmake/InputTargets.cmake)
include(cmake/EditorWidgetContracts.cmake)
if(HORO_BUILD_EDITOR_GUI)
    include(editor/widgets/Targets.cmake)
endif()

include(cmake/HostProtocolTargets.cmake)

include(runtime/ui/CaptionTargets.cmake)

include(runtime/accessibility/VisualTargets.cmake)

add_library(HoroGameplayAccessibility STATIC gameplay/accessibility/GameplayAccessibility.cpp)
add_library(HoroEngine::GameplayAccessibility ALIAS HoroGameplayAccessibility)
target_compile_features(HoroGameplayAccessibility PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayAccessibility PUBLIC HoroEngine::Foundation HoroEngine::GameplayApi)

# Optional adapter boundary; the baseline Platform target acquires no UI dependency.
add_library(HoroPlatformAccessibility STATIC platform/NullAccessibilityBridge.cpp platform/AccessibilitySettings.cpp)
add_library(HoroEngine::PlatformAccessibility ALIAS HoroPlatformAccessibility)
target_compile_features(HoroPlatformAccessibility PUBLIC cxx_std_20)
target_link_libraries(HoroPlatformAccessibility PUBLIC HoroEngine::Foundation)
add_subdirectory(runtime/console)

include(security/CoreTargets.cmake)

add_library(HoroSecurity STATIC security/MbedTlsSignatureProvider.cpp)
add_library(HoroEngine::Security ALIAS HoroSecurity)
target_compile_features(HoroSecurity PUBLIC cxx_std_20)
target_link_libraries(HoroSecurity PUBLIC HoroEngine::SecurityCore
        PRIVATE MbedTLS::mbedcrypto)

include(platform/code_query/Targets.cmake)

add_library(HoroPlatformProjectIo STATIC platform/NativeProjectIoOwners.cpp)
add_library(HoroEngine::PlatformProjectIo ALIAS HoroPlatformProjectIo)
target_compile_features(HoroPlatformProjectIo PUBLIC cxx_std_20)
target_link_libraries(HoroPlatformProjectIo PUBLIC HoroEngine::ProjectReadFilesApi
    PRIVATE HoroEngine::Platform HoroEngine::PlatformImmutableFileStorage HoroEngine::PlatformProjectReadFiles
        HoroRootedProjectOwnersInternal)

add_library(HoroPlatformImmutableFileStorage STATIC
    platform/file_storage/NativeImmutableFileStorage.cpp)
add_library(HoroEngine::PlatformImmutableFileStorage ALIAS HoroPlatformImmutableFileStorage)
target_compile_features(HoroPlatformImmutableFileStorage PUBLIC cxx_std_20)
target_link_libraries(HoroPlatformImmutableFileStorage PUBLIC HoroEngine::Foundation
    PRIVATE HoroRootedStorageNativeInternal HoroRootedProjectOwnersInternal)

add_library(HoroProjectCodeQuery STATIC
    application/code_query/ProjectCodeQuery.cpp
    application/code_query/ProjectCodeQueryValidation.cpp
    application/code_query/ProjectCodeQueryPages.cpp
    application/code_query/CodeQueryStoreProviders.cpp)
add_library(HoroEngine::ProjectCodeQuery ALIAS HoroProjectCodeQuery)
target_compile_features(HoroProjectCodeQuery PUBLIC cxx_std_20)
target_link_libraries(HoroProjectCodeQuery PUBLIC HoroEngine::ProjectReadFilesApi)

add_library(HoroMcpProjectCodeQuery STATIC mcp/ProjectCodeQueryTools.cpp)
add_library(HoroEngine::McpProjectCodeQuery ALIAS HoroMcpProjectCodeQuery)
target_compile_features(HoroMcpProjectCodeQuery PUBLIC cxx_std_20)
target_link_libraries(HoroMcpProjectCodeQuery PUBLIC HoroEngine::McpRegistry HoroEngine::ProjectCodeQuery)

include(editor/document/ReadSourceTargets.cmake)

# Non-installed, deliberately narrow native race-test contract. No repository-wide src visibility.
if (BUILD_TESTING)
    add_library(HoroProjectReadFilesTestingInternal INTERFACE)
    set(_horo_read_test_headers "${CMAKE_CURRENT_BINARY_DIR}/project_read_testing")
    file(MAKE_DIRECTORY "${_horo_read_test_headers}")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/platform/code_query/ProjectCodeFilesTesting.h"
        "${_horo_read_test_headers}/ProjectCodeFilesTesting.h")
    target_include_directories(HoroProjectReadFilesTestingInternal INTERFACE "${_horo_read_test_headers}")
    target_link_libraries(HoroProjectReadFilesTestingInternal INTERFACE HoroEngine::PlatformProjectReadFiles)
endif ()

add_library(HoroModelProvider STATIC editor/agent/ModelProvider.cpp)
add_library(HoroEngine::ModelProvider ALIAS HoroModelProvider)
target_compile_features(HoroModelProvider PUBLIC cxx_std_20)

add_library(HoroEditorAgentTurnInternal STATIC editor/agent/AgentTurn.cpp editor/agent/AgentContext.cpp)
target_compile_features(HoroEditorAgentTurnInternal PUBLIC cxx_std_20)
set(_horo_agent_turn_headers "${CMAKE_CURRENT_BINARY_DIR}/editor_agent_turn_headers")
file(MAKE_DIRECTORY "${_horo_agent_turn_headers}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/agent/AgentTurn.h" "${_horo_agent_turn_headers}/AgentTurn.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/agent/AgentContext.h" "${_horo_agent_turn_headers}/AgentContext.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/agent/AgentBackgroundTurn.h" "${_horo_agent_turn_headers}/AgentBackgroundTurn.h")
target_include_directories(HoroEditorAgentTurnInternal INTERFACE "${_horo_agent_turn_headers}")
target_link_libraries(HoroEditorAgentTurnInternal PUBLIC HoroEngine::ModelProvider HoroEngine::ProjectCodeQuery HoroEngine::AgentPolicy)

if(HORO_BUILD_EDITOR_GUI OR BUILD_TESTING)
    add_library(HoroEditorAgentHistoryInternal STATIC
        editor/agent/AgentConversationStore.cpp editor/agent/AgentHistorySession.cpp editor/agent/AgentHistoryReview.cpp)
    target_compile_features(HoroEditorAgentHistoryInternal PUBLIC cxx_std_20)
    set(_horo_agent_history_headers "${CMAKE_CURRENT_BINARY_DIR}/editor_agent_history_headers")
    file(MAKE_DIRECTORY "${_horo_agent_history_headers}")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/agent/AgentConversationStore.h" "${_horo_agent_history_headers}/AgentConversationStore.h")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/agent/AgentHistorySession.h" "${_horo_agent_history_headers}/AgentHistorySession.h")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/agent/AgentHistoryReview.h" "${_horo_agent_history_headers}/AgentHistoryReview.h")
    target_include_directories(HoroEditorAgentHistoryInternal INTERFACE "${_horo_agent_history_headers}")
    target_link_libraries(HoroEditorAgentHistoryInternal
        PUBLIC HoroEngine::Foundation HoroEngine::AgentPolicy
        PRIVATE HoroEngine::AssetSourcePublication HoroThirdParty::SQLite nlohmann_json::nlohmann_json)
endif()

add_library(HoroMcpEditorAgentToolsInternal STATIC editor/agent/AgentTurnMcp.cpp editor/agent/AgentLocalDiagnostics.cpp)
target_compile_features(HoroMcpEditorAgentToolsInternal PUBLIC cxx_std_20)
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/agent/AgentTurnMcp.h" "${_horo_agent_turn_headers}/AgentTurnMcp.h")
target_include_directories(HoroMcpEditorAgentToolsInternal INTERFACE "${_horo_agent_turn_headers}")
target_link_libraries(HoroMcpEditorAgentToolsInternal
    PUBLIC HoroEditorAgentTurnInternal HoroEngine::McpSession
    PRIVATE HoroEngine::McpController HoroEngine::McpProjectCodeQuery HoroFoundationJsonInternal)

add_library(HoroModelProviderAdapters STATIC editor/agent/ReferenceModelProviders.cpp editor/agent/ReferenceModelStream.cpp)
add_library(HoroEngine::ModelProviderAdapters ALIAS HoroModelProviderAdapters)
target_compile_features(HoroModelProviderAdapters PUBLIC cxx_std_20)
set(_horo_model_endpoint_headers "${CMAKE_CURRENT_BINARY_DIR}/editor_model_endpoint_headers")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/agent/ReferenceModelEndpoint.h"
    "${_horo_model_endpoint_headers}/ReferenceModelEndpoint.h")
target_include_directories(HoroModelProviderAdapters INTERFACE "$<BUILD_INTERFACE:${_horo_model_endpoint_headers}>")
target_link_libraries(HoroModelProviderAdapters
        PUBLIC HoroEngine::ModelProvider
        PRIVATE HoroEngine::Security nlohmann_json::nlohmann_json CURL::libcurl)

add_library(HoroMcpEditorLocalSceneTurnInternal STATIC editor/agent/AgentLocalSceneTurn.cpp)
target_compile_features(HoroMcpEditorLocalSceneTurnInternal PUBLIC cxx_std_20)
set(_horo_local_scene_turn_headers "${CMAKE_CURRENT_BINARY_DIR}/editor_local_scene_turn_headers")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/agent/AgentLocalSceneTurn.h"
    "${_horo_local_scene_turn_headers}/AgentLocalSceneTurn.h")
target_include_directories(HoroMcpEditorLocalSceneTurnInternal INTERFACE "${_horo_local_scene_turn_headers}")
target_link_libraries(HoroMcpEditorLocalSceneTurnInternal
    PUBLIC HoroEditorAgentTurnInternal
    PRIVATE HoroMcpEditorAgentToolsInternal HoroEngine::McpController HoroEngine::ModelProviderAdapters)

include(cmake/PlatformFileApiPathTarget.cmake)

include(platform/file_storage/Targets.cmake)

include(platform/NativeCapabilityTargets.cmake)

include(platform/ProcessTargets.cmake)

add_library(HoroPlatform STATIC
        platform/android/AndroidLifecycle.cpp
        platform/android/AndroidLifecycleAdapter.cpp
        platform/android/AndroidStorage.cpp
)

if (WIN32)
    target_compile_definitions(HoroPlatform PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    target_sources(HoroPlatform PRIVATE
            platform/windows/NativeCredentialBackend_Windows.cpp
            platform/windows/SecureRandom_Windows.cpp)
    target_link_libraries(HoroPlatform PRIVATE advapi32 bcrypt)
else ()
    target_sources(HoroPlatform PRIVATE
            platform/posix/SecureRandom_Posix.cpp)
    if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
        find_package(PkgConfig QUIET)
        if (PkgConfig_FOUND)
            pkg_check_modules(HORO_LIBSECRET QUIET IMPORTED_TARGET libsecret-1>=0.18)
        endif ()
    endif ()
    if (TARGET PkgConfig::HORO_LIBSECRET)
        target_sources(HoroPlatform PRIVATE platform/linux/NativeCredentialBackend_Linux.cpp)
        target_link_libraries(HoroPlatform PRIVATE PkgConfig::HORO_LIBSECRET)
    elseif (CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        target_sources(HoroPlatform PRIVATE platform/macos/NativeCredentialBackend_MacOS.cpp)
        target_link_libraries(HoroPlatform PRIVATE "-framework CoreFoundation")
    else ()
        target_sources(HoroPlatform PRIVATE platform/posix/NativeCredentialBackend_Posix.cpp)
    endif ()
    if (APPLE)
        target_link_libraries(HoroPlatform PRIVATE "-framework Security")
    endif ()
endif ()

if (ANDROID)
    target_link_libraries(HoroPlatform PRIVATE android)
endif ()

add_library(HoroEngine::Platform ALIAS HoroPlatform)

target_compile_features(HoroPlatform PUBLIC cxx_std_20)
target_include_directories(HoroPlatform
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(HoroPlatform PUBLIC HoroEngine::Foundation HoroEngine::SecurityCore HoroEngine::PlatformErrors
        HoroEngine::PlatformFileStorage HoroEngine::PlatformProcess HoroEngine::PlatformDynamicLibrary)

# Desktop integration is optional and never adds native UI dependencies to the baseline platform target.
add_library(HoroPlatformDesktop STATIC platform/desktop/FileManager.cpp)
add_library(HoroEngine::PlatformDesktop ALIAS HoroPlatformDesktop)
target_compile_features(HoroPlatformDesktop PUBLIC cxx_std_20)
target_link_libraries(HoroPlatformDesktop PUBLIC HoroEngine::Foundation)
if (HORO_BUILD_EDITOR_GUI AND WIN32)
    target_sources(HoroPlatformDesktop PRIVATE platform/desktop/FileManagerWindows.cpp)
    target_link_libraries(HoroPlatformDesktop PRIVATE shell32 ole32)
elseif (HORO_BUILD_EDITOR_GUI AND APPLE)
    set(_HORO_FILE_MANAGER_MAC_SOURCE platform/desktop/FileManagerMac.mm)
    set_source_files_properties(${_HORO_FILE_MANAGER_MAC_SOURCE} PROPERTIES
            LANGUAGE CXX COMPILE_OPTIONS "-x;objective-c++")
    target_sources(HoroPlatformDesktop PRIVATE ${_HORO_FILE_MANAGER_MAC_SOURCE})
    target_link_libraries(HoroPlatformDesktop PRIVATE "-framework AppKit")
elseif (HORO_BUILD_EDITOR_GUI AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(HoroPlatformDesktop PRIVATE platform/desktop/FileManagerLinux.cpp)
    target_link_libraries(HoroPlatformDesktop PRIVATE ${HORO_SDL3_TARGET})
else ()
    target_sources(HoroPlatformDesktop PRIVATE platform/desktop/FileManagerUnsupported.cpp)
endif ()
add_library(HoroPlatformServices STATIC
        platform_services/PlatformDiagnostics.cpp
        platform_services/AchievementDefinitionRegistry.cpp
        platform_services/PlatformCloudObjects.cpp
        platform_services/PlatformAchievementCoordinator.cpp
        platform_services/PlatformOfflineQueue.cpp
        platform_services/PlatformOfflineQueueAdmission.cpp
        platform_services/PlatformOfflineQueueErrors.cpp
        platform_services/PlatformOfflineQueueLifecycle.cpp
        platform_services/PlatformOfflineQueueRetry.cpp
        platform_services/PlatformDefinitionErrors.cpp
        platform_services/PlatformDefinitionRegistries.cpp
        platform_services/PlatformPresenceCoordinator.cpp
        platform_services/PlatformFriendsCoordinator.cpp
        platform_services/PlatformOfflineQueueStorageErrors.cpp
        platform_services/PlatformOfflineQueueStorage.cpp
        platform_services/PlatformProgressionErrors.cpp
        platform_services/PlatformProgressionIdempotency.cpp
        platform_services/PlatformProgressionCoalescer.cpp
        platform_services/PlatformProgressionReplay.cpp
        platform_services/PlatformProjectConfiguration.cpp
        platform_services/PlatformProjectSettings.cpp
        platform_services/PlatformProviderManifestCook.cpp
        platform_services/PlatformRequest.cpp
        platform_services/PlatformRequestCompletion.cpp
        platform_services/PlatformRequestErrors.cpp
        platform_services/PlatformServiceErrors.cpp
        platform_services/PlatformServicesBackend.cpp
        platform_services/PlatformServicesFrontend.cpp
        platform_services/PlatformServicesNullBackend.cpp
        platform_services/PlatformServicesComposition.cpp
        platform_services/PlatformSessionObserver.cpp
        platform_services/PlatformSessionBinding.cpp
        platform_services/PlatformServicesMetrics.cpp
        platform_services/PlatformStatCacheErrors.cpp
        platform_services/PlatformStatCacheCoordinator.cpp
        platform_services/PlatformStableIdRegistry.cpp
        platform_services/PlatformStableIdRegistryEncoding.cpp
        platform_services/PlatformUserSession.cpp
)
add_library(HoroEngine::PlatformServices ALIAS HoroPlatformServices)
target_compile_features(HoroPlatformServices PUBLIC cxx_std_20)
target_link_libraries(HoroPlatformServices PUBLIC HoroEngine::Foundation HoroEngine::Platform PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroPlatformServicesAuthoring STATIC
    application/project/PlatformServicesLedgerCodec.cpp
    application/project/PlatformServicesDefinitionCodec.cpp
    application/project/PlatformServicesProjectInitialization.cpp
    application/project/PlatformServicesProjectSources.cpp
    application/project/PlatformServicesProjectCook.cpp
)
add_library(HoroEngine::PlatformServicesAuthoring ALIAS HoroPlatformServicesAuthoring)
target_compile_features(HoroPlatformServicesAuthoring PUBLIC cxx_std_20)
target_link_libraries(HoroPlatformServicesAuthoring
    PUBLIC HoroEngine::PlatformServices HoroEngine::ProjectCompatibility HoroEngine::AssetSourcePublication
    PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroProgressionApplication STATIC application/ProgressionUseCases.cpp)
add_library(HoroEngine::ProgressionApplication ALIAS HoroProgressionApplication)
target_compile_features(HoroProgressionApplication PUBLIC cxx_std_20)
target_link_libraries(HoroProgressionApplication PUBLIC HoroEngine::PlatformServices)

include(packages/MetadataTargets.cmake)
include(packages/verification/PublisherEvidenceTargets.cmake)

add_library(HoroPackageSecurity STATIC
        packages/restore/GameplaySourceLibrary.cpp
        packages/restore/PackageInstall.cpp
        packages/restore/PackageInstallErrors.cpp
        packages/restore/PackageRestore.cpp
        packages/restore/PackageRestoreService.cpp
        packages/restore/PackageRestoreErrors.cpp
        packages/verification/PackagePublisherVerification.cpp
)
add_library(HoroEngine::PackageSecurity ALIAS HoroPackageSecurity)
target_compile_features(HoroPackageSecurity PUBLIC cxx_std_20)
target_link_libraries(HoroPackageSecurity PUBLIC HoroEngine::Foundation HoroPackages HoroEngine::Security HoroEngine::PackagePublisherEvidence
    PRIVATE nlohmann_json::nlohmann_json)

include(application/release/VerificationTargets.cmake)

add_library(HoroReleaseBuild STATIC
        application/release/ReleaseBuildProvenance.cpp
        application/release/ReleaseBuildProvenanceCapture.cpp
        application/release/ReleasePipelineExecutor.cpp
        application/release/ReleasePackageProducer.cpp
        application/release/ReleasePublication.cpp
        application/release/ReleaseSigningBoundary.cpp
        application/release/ReleaseTargetMatrix.cpp
)
add_library(HoroEngine::ReleaseBuild ALIAS HoroReleaseBuild)
target_compile_features(HoroReleaseBuild PUBLIC cxx_std_20)
target_link_libraries(HoroReleaseBuild PUBLIC HoroEngine::ReleaseVerification PRIVATE nlohmann_json::nlohmann_json)

include(application/project/CompatibilityTargets.cmake)
include(application/project_migration/CoreTargets.cmake)

add_library(HoroApplication STATIC application/observability/HostObservability.cpp)
add_library(HoroEngine::Application ALIAS HoroApplication)
target_compile_features(HoroApplication PUBLIC cxx_std_20)
target_link_libraries(HoroApplication PUBLIC HoroEngine::Foundation HoroEngine::ProjectMigrationCore HoroEngine::ReleaseBuild)

add_library(HoroSaveProfileProgression STATIC application/save/SaveProfileProgression.cpp)
target_compile_features(HoroSaveProfileProgression PUBLIC cxx_std_20)
target_include_directories(HoroSaveProfileProgression PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/application/save/include>")
target_link_libraries(HoroSaveProfileProgression PUBLIC HoroEngine::SaveCatalog)

add_library(HoroSaveMigrationCopy STATIC application/save/SaveMigrationCopy.cpp)
target_compile_features(HoroSaveMigrationCopy PUBLIC cxx_std_20)
target_include_directories(HoroSaveMigrationCopy PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/application/save/include>")
target_link_libraries(HoroSaveMigrationCopy PUBLIC HoroEngine::Runtime)

add_library(HoroSaveArchiveInspection STATIC application/save/SaveArchiveInspection.cpp)
target_compile_features(HoroSaveArchiveInspection PUBLIC cxx_std_20)
target_include_directories(HoroSaveArchiveInspection PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/application/save/include>")
target_link_libraries(HoroSaveArchiveInspection PUBLIC HoroEngine::Runtime HoroEngine::PlatformProjectReadFiles)

add_library(HoroSaveReleaseVerification STATIC application/save_release/SaveRelease.cpp)
target_compile_features(HoroSaveReleaseVerification PUBLIC cxx_std_20)
target_include_directories(HoroSaveReleaseVerification PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/application/save_release/include>")
target_link_libraries(HoroSaveReleaseVerification PUBLIC HoroEngine::Runtime HoroEngine::ReleaseVerification
        PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroSaveCloudTransport STATIC
        application/cloud_save/CloudSaveConflict.cpp
        application/cloud_save/CloudSaveConflictPresentation.cpp
        application/cloud_save/CloudSaveMutationJournal.cpp
        application/cloud_save/CloudSaveReplayQueue.cpp
        application/cloud_save/CloudSaveTransport.cpp
        application/cloud_save/CloudSaveUpload.cpp)
target_compile_features(HoroSaveCloudTransport PUBLIC cxx_std_20)
target_include_directories(HoroSaveCloudTransport PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/application/cloud_save/include>")
target_link_libraries(HoroSaveCloudTransport PUBLIC HoroEngine::Runtime HoroEngine::PlatformServices)

add_library(HoroReleaseProcess STATIC
        application/release/ReleaseProcess.cpp
        application/release/ReleaseCandidatePublisher.cpp)
add_library(HoroEngine::ReleaseProcess ALIAS HoroReleaseProcess)
target_compile_features(HoroReleaseProcess PUBLIC cxx_std_20)
target_link_libraries(HoroReleaseProcess PUBLIC HoroEngine::ReleaseBuild HoroEngine::Platform)

add_library(HoroReleaseService STATIC application/release/ReleaseService.cpp application/release/ReleaseRunHistory.cpp)
add_library(HoroEngine::ReleaseService ALIAS HoroReleaseService)
target_compile_features(HoroReleaseService PUBLIC cxx_std_20)
target_link_libraries(HoroReleaseService PUBLIC HoroEngine::ReleaseBuild HoroEngine::Foundation PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroReleaseGitHub STATIC application/release/GitHubReleasePublication.cpp)
add_library(HoroEngine::ReleaseGitHub ALIAS HoroReleaseGitHub)
target_compile_features(HoroReleaseGitHub PUBLIC cxx_std_20)
target_link_libraries(HoroReleaseGitHub PUBLIC HoroEngine::ReleaseBuild PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroReleaseGitHubCli STATIC application/release/GitHubReleaseCliClient.cpp)
add_library(HoroEngine::ReleaseGitHubCli ALIAS HoroReleaseGitHubCli)
target_compile_features(HoroReleaseGitHubCli PUBLIC cxx_std_20)
target_link_libraries(HoroReleaseGitHubCli PUBLIC HoroEngine::ReleaseGitHub HoroEngine::Platform
        PRIVATE nlohmann_json::nlohmann_json)
if(WIN32)
    target_link_libraries(HoroReleaseGitHubCli PRIVATE advapi32)
endif()

add_library(HoroUpdateManifest STATIC application/release/UpdateManifest.cpp application/release/UpdateManifestErrors.cpp
        application/release/UpdateSignatureCodec.cpp application/release/UpdateTrustRoot.cpp)
add_library(HoroEngine::UpdateManifest ALIAS HoroUpdateManifest)
target_compile_features(HoroUpdateManifest PUBLIC cxx_std_20)
target_link_libraries(HoroUpdateManifest PUBLIC HoroEngine::ReleaseVerification HoroEngine::Security PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroUpdateDiscovery STATIC application/release/UpdateDiscovery.cpp application/release/UpdateDiscoveryErrors.cpp)
add_library(HoroEngine::UpdateDiscovery ALIAS HoroUpdateDiscovery)
target_compile_features(HoroUpdateDiscovery PUBLIC cxx_std_20)
target_link_libraries(HoroUpdateDiscovery PUBLIC HoroEngine::UpdateManifest)

add_library(HoroUpdateTransfer STATIC application/release/UpdateTransfer.cpp application/release/UpdateTransferErrors.cpp
        application/release/UpdateArchiveIndex.cpp application/release/UpdateStagedTree.cpp application/release/UpdateFileDelta.cpp
        application/release/UpdateTransferCheckpointStore.cpp)
add_library(HoroEngine::UpdateTransfer ALIAS HoroUpdateTransfer)
target_compile_features(HoroUpdateTransfer PUBLIC cxx_std_20)
target_link_libraries(HoroUpdateTransfer PUBLIC HoroEngine::UpdateManifest)

add_library(HoroUpdateDownload STATIC application/release/UpdateDownloadSession.cpp
        application/release/UpdateHttpResponse.cpp application/release/UpdateHttpDownload.cpp
        application/release/UpdateStageReady.cpp application/release/UpdateStageFileOperations.cpp
        application/release/UpdateZipStaging.cpp
        application/release/UpdateTarGzipIndex.cpp
        application/release/UpdateTarGzipStaging.cpp
        application/release/UpdateDeltaStaging.cpp
        application/release/UpdateDeltaZipRepack.cpp
        application/release/UpdateSelectedZipStaging.cpp
        application/release/UpdateZipPackageProducer.cpp application/release/UpdateZipStagingJob.cpp
        application/release/UpdateTarGzipStagingJob.cpp)
add_library(HoroEngine::UpdateDownload ALIAS HoroUpdateDownload)
target_compile_features(HoroUpdateDownload PUBLIC cxx_std_20)
target_compile_definitions(HoroUpdateDownload PRIVATE $<$<PLATFORM_ID:Windows>:NOMINMAX>)
target_link_libraries(HoroUpdateDownload PUBLIC HoroEngine::UpdateTransfer HoroEngine::Platform HoroEngine::ReleaseBuild
        PRIVATE CURL::libcurl miniz)

add_library(HoroUpdateOfflineSource STATIC application/release/UpdateOfflineSource.cpp application/release/UpdateOfflineSourceErrors.cpp)
add_library(HoroEngine::UpdateOfflineSource ALIAS HoroUpdateOfflineSource)
target_compile_features(HoroUpdateOfflineSource PUBLIC cxx_std_20)
target_link_libraries(HoroUpdateOfflineSource PUBLIC HoroEngine::UpdateDiscovery HoroEngine::UpdateDownload HoroEngine::Platform)

add_library(HoroUpdateActivation STATIC application/release/UpdateActivation.cpp application/release/UpdateActivationErrors.cpp
        application/release/UpdateProductProcess.cpp
        application/release/BootstrapInstallation.cpp application/release/BootstrapInstallationErrors.cpp
        application/release/PortableBootstrapOwnedFiles.cpp
        application/release/UpdateRollback.cpp application/release/UpdateRollbackErrors.cpp
        application/release/UpdateRetention.cpp application/release/UpdateRetentionErrors.cpp)
add_library(HoroEngine::UpdateActivation ALIAS HoroUpdateActivation)
target_compile_features(HoroUpdateActivation PUBLIC cxx_std_20)
target_link_libraries(HoroUpdateActivation PUBLIC HoroEngine::UpdateDownload HoroEngine::Platform)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(HoroUpdateActivation PRIVATE application/release/LinuxPortableBootstrapHost.cpp)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Windows" OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    target_sources(HoroUpdateActivation PRIVATE application/release/ZipPortableBootstrapHost.cpp)
endif()

add_library(HoroUserStateMigration STATIC application/release/UserStateMigration.cpp
        application/release/UserStateMigrationErrors.cpp)
add_library(HoroEngine::UserStateMigration ALIAS HoroUserStateMigration)
target_compile_features(HoroUserStateMigration PUBLIC cxx_std_20)
target_link_libraries(HoroUserStateMigration PUBLIC HoroEngine::Platform)

add_library(HoroProjectMigrations STATIC
        application/project_migrations/PrefabSourceMigrationPlan.cpp
        editor/project_model/ProjectMigrationTransaction.cpp
        editor/project_model/ProjectOpenPreflight.cpp
        ${HORO_PROJECT_MIGRATION_CATALOG_CPP}
        ${HORO_PROJECT_MIGRATION_SOURCES}
)
add_library(HoroEngine::ProjectMigrations ALIAS HoroProjectMigrations)
target_compile_features(HoroProjectMigrations PUBLIC cxx_std_20)
set(_horo_migration_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/project-migration-catalog")
foreach(source IN LISTS HORO_PROJECT_MIGRATION_SOURCES)
    if(source MATCHES "/ProjectMigration\\.cpp$")
        get_filename_component(definition_directory "${source}" DIRECTORY)
        set(header "${definition_directory}/ProjectMigration.h")
        file(RELATIVE_PATH include_path "${PROJECT_SOURCE_DIR}" "${header}")
        horo_forward_build_header("${header}" "${_horo_migration_headers}/${include_path}")
    endif()
endforeach()
target_include_directories(HoroProjectMigrations PRIVATE "${_horo_migration_headers}" "${HORO_GENERATED_DIR}")
target_link_libraries(HoroProjectMigrations PUBLIC HoroEngine::ProjectMigrationCore HoroEngine::ProjectMutationGuard
        PRIVATE HoroProjectErrorContractsInternal HoroEngine::ProjectNetworkSettings HoroEngine::NavigationProjectSettings
                HoroEngine::ProjectSurfaceSettings HoroEngine::NavigationApi
                HoroEngine::AssetCatalog HoroEngine::PlatformServicesAuthoring nlohmann_json::nlohmann_json)
add_dependencies(HoroProjectMigrations HoroProjectMigrationCatalog)

add_library(HoroNavigationProjectSettings STATIC application/project/NavigationProjectSettingsStore.cpp
        application/project/NavigationProjectSettings.cpp
        application/project/NavigationProjectSettingsCodec.cpp)
add_library(HoroEngine::NavigationProjectSettings ALIAS HoroNavigationProjectSettings)
target_compile_features(HoroNavigationProjectSettings PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationProjectSettings PUBLIC HoroEngine::AssetSourcePublication HoroEngine::NavigationApi
        PRIVATE nlohmann_json::nlohmann_json)

include(application/project/SettingsTargets.cmake)

include(runtime/save/ApiTargets.cmake)
include(runtime/save/ProjectionTargets.cmake)

include(foundation/time/DurationTargets.cmake)

include(cmake/RuntimeFrameTargets.cmake)

add_library(HoroSaveCanonicalData STATIC
        runtime/save/SaveArchiveMetadata.cpp
        runtime/save/SaveCanonicalCodec.cpp
        runtime/save/SaveCanonicalScalarCodec.cpp
        runtime/save/SaveCanonicalCompositeWriter.cpp
        runtime/save/SaveCanonicalCompositeReader.cpp
        runtime/save/SaveReference.cpp
)
add_library(HoroEngine::SaveCanonicalData ALIAS HoroSaveCanonicalData)
target_compile_features(HoroSaveCanonicalData PUBLIC cxx_std_20)
target_link_libraries(HoroSaveCanonicalData PUBLIC HoroEngine::Foundation HoroEngine::SaveSceneContracts
        PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroRuntime STATIC
        runtime/save/SaveStorageErrors.cpp
        runtime/save/SaveProtectionErrors.cpp
        runtime/save/SaveDiagnostics.cpp
        runtime/save/SaveTelemetry.cpp
        runtime/save/SaveTelemetrySummary.cpp
        runtime/save/SaveRootResolver.cpp
        runtime/save/SaveFilesystemStorage.cpp
        runtime/save/SaveSlotRetentionCloudCatalog.cpp
        runtime/save/SaveSlotRetention.cpp
        runtime/save/SaveSlotRetentionPublication.cpp
        runtime/save/SaveSlotRetentionAccess.cpp
        runtime/save/SaveSlotLifecycle.cpp
        runtime/save/SaveSlotLifecycleExecution.cpp
        runtime/save/SaveSlotLifecycleRecovery.cpp
        runtime/save/SaveSlotLifecycleArchive.cpp
        runtime/save/SaveSlotLifecycleCatalog.cpp
        runtime/save/SaveSlotLifecycleCloud.cpp
        runtime/save/SaveParticipation.cpp
        runtime/save/SaveCaptureSnapshot.cpp
        runtime/save/SaveWorldSnapshot.cpp
        runtime/save/RuntimeSaveSession.cpp
        runtime/save/RuntimeSaveSessionHandoff.cpp
        runtime/save/SaveRestoreTransaction.cpp
        runtime/save/SaveGameplayCheckpoint.cpp
        runtime/save/SaveRestoreTransactionReferences.cpp
        runtime/save/SaveCompatibility.cpp
        runtime/save/SaveMigration.cpp
        runtime/save/SaveMigrationExecutor.cpp
        runtime/save/SaveMigrationPlanner.cpp
        runtime/save/SaveMigrationRegistry.cpp
        runtime/save/SaveMigrationValidation.cpp
        runtime/save/SaveArchiveFraming.cpp
        runtime/save/SaveChunkCompression.cpp
        runtime/save/SaveArchiveFinalization.cpp
        runtime/save/SaveArchiveContainerWriter.cpp
        runtime/save/SaveSceneCanonicalState.cpp
        runtime/save/SaveDeltaSnapshot.cpp
        runtime/save/SaveSceneCanonicalPreservation.cpp
        runtime/save/SaveArchiveFraming.cpp
        runtime/save/SaveArchiveReader.cpp
        runtime/save/SaveArchiveReaderEnvelope.cpp
        runtime/save/SaveArchiveReaderValidation.cpp
        runtime/save/SaveArchiveProtection.cpp
        runtime/save/SaveArchiveAuthenticity.cpp
        runtime/save/SaveThumbnailArchive.cpp
        runtime/save/SaveThumbnailCodec.cpp
        runtime/save/SaveThumbnailCapture.cpp
        runtime/save/SaveThumbnailErrors.cpp
        runtime/save/SaveCloudRevisionMetadata.cpp
        runtime/save/SaveCloudRevisionErrors.cpp
        runtime/save/SaveStorageAdapter.cpp
        runtime/save/SaveSlotCommitTransaction.cpp
        runtime/save/SaveSlotRecovery.cpp
        runtime/save/SaveStoragePolicy.cpp
        runtime/save/SaveOperation.cpp
        runtime/save/SaveCommandErrors.cpp
        runtime/save/SaveOperationArbiter.cpp
        runtime/save/SaveShutdown.cpp
        runtime/save/SaveOperationRetry.cpp
        runtime/save/SaveProjectPolicy.cpp
        runtime/save/SaveSafePointCoordinator.cpp
        runtime/save/SaveCaptureBarrier.cpp
)
add_library(HoroEngine::Runtime ALIAS HoroRuntime)
target_compile_features(HoroRuntime PUBLIC cxx_std_20)
target_include_directories(HoroRuntime PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(HoroRuntime PUBLIC HoroEngine::SceneIdentity HoroEngine::Foundation HoroEngine::SaveApi HoroEngine::RuntimeFrame
        HoroEngine::SaveCanonicalData HoroEngine::SaveCatalog
        PRIVATE nlohmann_json::nlohmann_json utf8proc miniz)

add_library(HoroSaveInteraction STATIC runtime/save/SaveCommands.cpp runtime/save/SaveGameBrowser.cpp)
add_library(HoroEngine::SaveInteraction ALIAS HoroSaveInteraction)
target_compile_features(HoroSaveInteraction PUBLIC cxx_std_20)
target_link_libraries(HoroSaveInteraction PUBLIC HoroEngine::Runtime HoroEngine::SaveManagerProjection HoroEngine::UiAccessibilityTypes)

add_library(HoroSaveAutomation STATIC
    runtime/save/SaveAutosaveScheduler.cpp
    runtime/save/SaveAutosaveCapture.cpp
    runtime/save/SaveEventTriggers.cpp
    runtime/save/SaveEventAdmission.cpp)
add_library(HoroEngine::SaveAutomation ALIAS HoroSaveAutomation)
target_compile_features(HoroSaveAutomation PUBLIC cxx_std_20)
target_link_libraries(HoroSaveAutomation PUBLIC HoroEngine::Runtime)

add_library(HoroSaveRepository STATIC EXCLUDE_FROM_ALL
        runtime/save/SaveRepository.cpp
        runtime/save/SaveRepositoryTimeline.cpp
        runtime/save/SaveRepositoryCell.cpp
        runtime/save/SaveRepositoryAccount.cpp
        runtime/save/SavePersistentEntity.cpp)
add_library(HoroEngine::SaveRepository ALIAS HoroSaveRepository)
target_compile_features(HoroSaveRepository PUBLIC cxx_std_20)
target_link_libraries(HoroSaveRepository PUBLIC HoroEngine::SaveApi)

if(HORO_BUILD_SAVE_REPOSITORY_STORAGE OR BUILD_TESTING)
    add_library(HoroSaveRepositoryStorage STATIC EXCLUDE_FROM_ALL application/save_repository/SaveRepositoryStorage.cpp)
    add_library(HoroEngine::SaveRepositoryStorage ALIAS HoroSaveRepositoryStorage)
    target_compile_features(HoroSaveRepositoryStorage PUBLIC cxx_std_20)
    target_link_libraries(HoroSaveRepositoryStorage PUBLIC HoroEngine::SaveRepository PRIVATE HoroThirdParty::SQLite)
endif()

add_library(HoroSaveTestCompositions STATIC runtime/save/SaveTestCompositions.cpp)
add_library(HoroEngine::SaveTestCompositions ALIAS HoroSaveTestCompositions)
target_compile_features(HoroSaveTestCompositions PUBLIC cxx_std_20)
target_link_libraries(HoroSaveTestCompositions PUBLIC HoroEngine::Runtime)

include(runtime/networking/CoreTargets.cmake)

if(HORO_BUILD_NETWORK_GNS)
    add_library(HoroNetworkTransportGNSFactoryInternal INTERFACE)
    target_include_directories(HoroNetworkTransportGNSFactoryInternal INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/networking/gns/factory>)
    target_link_libraries(HoroNetworkTransportGNSFactoryInternal INTERFACE HoroEngine::NetworkApi HoroEngine::NetworkRuntime)
    add_library(HoroNetworkTransportGNS STATIC
        runtime/networking/gns/GnsAddressResolution.h
        runtime/networking/gns/GnsAddressResolution.cpp
        runtime/networking/gns/factory/GnsTransportFactory.h
        runtime/networking/gns/GnsTransportInternal.h
        runtime/networking/gns/GnsTransport.cpp
        runtime/networking/gns/GnsTransportLifecycle.cpp
        runtime/networking/gns/GnsNativeHost.h
        runtime/networking/gns/GnsNativeCall.h
        runtime/networking/gns/GnsTransportPackets.cpp
        runtime/networking/gns/GnsTransportDiagnostics.cpp
        runtime/networking/gns/GnsSecurityInternal.h
        runtime/networking/gns/GnsSecurity.cpp
        runtime/networking/gns/GnsSecurityTransport.cpp
    )
    add_library(HoroEngine::NetworkTransportGNS ALIAS HoroNetworkTransportGNS)
    target_compile_features(HoroNetworkTransportGNS PUBLIC cxx_std_20)
    target_compile_definitions(HoroNetworkTransportGNS PRIVATE $<$<PLATFORM_ID:Windows>:NOMINMAX>)
    target_link_libraries(HoroNetworkTransportGNS PUBLIC HoroNetworkTransportGNSFactoryInternal
        PRIVATE GameNetworkingSockets::static c-ares::cares)
    target_include_directories(HoroNetworkTransportGNS PRIVATE "${HORO_GNS_SELECTED_SOURCE_DIR}/src/steamnetworkingsockets")
endif()

include(runtime/ui/Targets.cmake)
add_library(HoroUiAnimationRuntimeIntegration STATIC
        runtime/ui/integration/UiAnimationRuntimeParticipant.cpp
        runtime/ui/integration/UiAnimationRuntimeFrames.cpp
        runtime/ui/integration/UiAnimationRuntimeReload.cpp
        runtime/ui/integration/UiAnimationClockController.cpp)
add_library(HoroEngine::UiAnimationRuntimeIntegration ALIAS HoroUiAnimationRuntimeIntegration)
target_compile_features(HoroUiAnimationRuntimeIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroUiAnimationRuntimeIntegration PUBLIC HoroEngine::RuntimeFrame HoroEngine::RuntimeUiCore)
target_include_directories(HoroUiAnimationRuntimeIntegration PRIVATE
        $<TARGET_PROPERTY:HoroRationalDurationInternal,INTERFACE_INCLUDE_DIRECTORIES>)
add_dependencies(HoroUiAnimationRuntimeIntegration HoroRationalDurationInternal)
# Non-installed application-boundary source qualification; RuntimeUi retains its own dependency direction.
add_library(HoroUiAnimationIntegrationInternal INTERFACE)
target_include_directories(HoroUiAnimationIntegrationInternal INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/ui/integration>)
target_link_libraries(HoroUiAnimationIntegrationInternal INTERFACE HoroEngine::RuntimeFrame HoroEngine::RuntimeUiCore)

include(ui_templates/Targets.cmake)

add_library(HoroProjectAssetImportApplication STATIC
        application/assets/ProjectAssetImportCommitter.cpp
        application/assets/VfxEffectImporter.cpp
        application/assets/VfxGraphSource.cpp
)
add_library(HoroEngine::ProjectAssetImportApplication ALIAS HoroProjectAssetImportApplication)
target_compile_features(HoroProjectAssetImportApplication PUBLIC cxx_std_20)
target_link_libraries(HoroProjectAssetImportApplication
        PUBLIC HoroEngine::AssetImportOperations HoroEngine::Foundation HoroEngine::ProjectMutationGuard
        PRIVATE HoroEngine::AssetSourcePublication)

add_library(HoroUiTemplateHost STATIC
        application/ui/UiTemplateCaptureControls.cpp
        application/ui/UiTemplateInputLease.cpp
        application/ui/UiTemplateHostCook.cpp
        application/ui/UiTemplateHostComposition.cpp
        application/ui/UiTemplateHostSemantics.cpp
        application/ui/UiTemplateHost.cpp)
add_library(HoroEngine::UiTemplateHost ALIAS HoroUiTemplateHost)
target_compile_features(HoroUiTemplateHost PUBLIC cxx_std_20)
target_link_libraries(HoroUiTemplateHost PUBLIC HoroEngine::UiTemplateInstances HoroEngine::RuntimeUi
        HoroEngine::AssetCookInputs HoroEngine::PackageSecurity HoroEngine::ProjectMutationGuard)

add_library(HoroGameplaySceneContracts STATIC
        gameplay/api/PersistenceRegistration.cpp
        gameplay/api/GameplayRegistration.cpp
        gameplay/api/GameServiceRegistryDetail.h
        gameplay/api/GameServiceValidation.cpp
        gameplay/api/GameServiceGraph.cpp
        gameplay/api/GameServiceSchedule.cpp
        gameplay/api/GameServiceRegistry.cpp
)
add_library(HoroEngine::GameplaySceneContracts ALIAS HoroGameplaySceneContracts)
target_compile_features(HoroGameplaySceneContracts PUBLIC cxx_std_20)
target_link_libraries(HoroGameplaySceneContracts PUBLIC HoroEngine::Foundation HoroEngine::GameplayAuthoringModel HoroEngine::SaveSceneContracts)

add_library(HoroGameplayBuildFingerprint STATIC gameplay/api/GameplayBuildFingerprint.cpp)
add_library(HoroEngine::GameplayBuildFingerprint ALIAS HoroGameplayBuildFingerprint)
target_compile_features(HoroGameplayBuildFingerprint PUBLIC cxx_std_20)
target_compile_definitions(HoroGameplayBuildFingerprint PRIVATE HORO_GAMEPLAY_SDK_FINGERPRINT="${HORO_GAMEPLAY_SDK_FINGERPRINT}")

add_library(HoroGameplayApi STATIC
        gameplay/api/NativeDecisionNode.cpp
        gameplay/api/NativePerceptionSense.cpp
        gameplay/api/GameEventRegistry.cpp
        gameplay/api/ReplicationRegistration.cpp
        gameplay/api/SystemRegistryDetail.h
        gameplay/api/SystemValidation.cpp
        gameplay/api/SystemGraph.cpp
        gameplay/api/SystemAccessValidation.cpp
        gameplay/api/SystemDescriptorValidation.cpp
        gameplay/api/SystemReachability.cpp
        gameplay/api/SystemSchedule.cpp
        gameplay/api/SystemRegistry.cpp
        gameplay/api/GameModule.cpp
)
add_library(HoroEngine::GameplayApi ALIAS HoroGameplayApi)
target_compile_features(HoroGameplayApi PUBLIC cxx_std_20)
target_include_directories(HoroGameplayApi PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(HoroGameplayApi PUBLIC HoroEngine::Foundation HoroEngine::NetworkApi HoroEngine::SaveApi HoroEngine::AI
        HoroEngine::GameplayBuildFingerprint
        HoroEngine::VisualAccessibility HoroEngine::GameplayAuthoringModel HoroEngine::GameplaySceneContracts)
foreach(target HoroGameplaySceneContracts HoroGameplayApi)
    # Header-only implementation detail. Keep it out of the exported SDK link graph.
    target_include_directories(${target} PRIVATE
        "$<TARGET_PROPERTY:HoroGameplayIdentityValidationInternal,INTERFACE_INCLUDE_DIRECTORIES>")
endforeach()

include(runtime/scene/DefinitionTargets.cmake)

add_library(HoroRuntimeSceneCore STATIC
        runtime/scene/RuntimeScene.cpp
        runtime/scene/RuntimeSceneInitialPlacement.cpp
        runtime/scene/RuntimeSceneCommandApplier.h
        runtime/scene/RuntimeSceneBaseline.cpp
        runtime/scene/RuntimeSceneBaselineCommands.cpp
        runtime/scene/RuntimeSceneView.cpp
)
add_library(HoroEngine::RuntimeSceneCore ALIAS HoroRuntimeSceneCore)
target_compile_features(HoroRuntimeSceneCore PUBLIC cxx_std_20)
target_link_libraries(HoroRuntimeSceneCore
        PUBLIC HoroEngine::Foundation HoroEngine::RuntimeFrame HoroEngine::SaveSceneContracts
                HoroEngine::GameplaySceneContracts HoroEngine::UiSceneContracts
                HoroEngine::SceneAuthoring HoroEngine::SceneTriggerBinding HoroEngine::RuntimeSceneDefinition
        PRIVATE HoroRuntimeSceneErrorsInternal)

add_library(HoroRuntimeSceneService STATIC
        runtime/scene/SceneInstances.cpp
        runtime/scene/ActivatedSceneInstances.cpp
        runtime/scene/RuntimeSceneService.cpp
        runtime/scene/RuntimeSceneServicePublication.cpp
        runtime/scene/RuntimeSceneServiceRetirement.cpp
)
add_library(HoroEngine::RuntimeSceneService ALIAS HoroRuntimeSceneService)
target_compile_features(HoroRuntimeSceneService PUBLIC cxx_std_20)
target_link_libraries(HoroRuntimeSceneService PUBLIC HoroEngine::RuntimeSceneCore
        PRIVATE HoroEngine::SaveSceneContracts HoroRuntimeSceneErrorsInternal)

add_library(HoroRuntimeScene STATIC
        runtime/scene/PersistentEntityIdentity.cpp
        runtime/scene/SaveableComponentState.cpp
        runtime/scene/RestoreReferenceGraph.cpp
        runtime/scene/SceneRestoreBundle.cpp
        runtime/scene/SavedSceneBootstrap.cpp
        runtime/scene/SaveContentRequirements.cpp
        runtime/scene/InstalledSaveContent.cpp
        runtime/scene/SaveContentReconciliation.cpp
        runtime/scene/SaveContentWorld.cpp
        runtime/scene/SaveContentSnapshot.cpp
)
add_library(HoroEngine::RuntimeScene ALIAS HoroRuntimeScene)
target_compile_features(HoroRuntimeScene PUBLIC cxx_std_20)
target_link_libraries(HoroRuntimeScene PUBLIC HoroEngine::RuntimeSceneService HoroEngine::Runtime
        PRIVATE HoroRuntimeSceneErrorsInternal)

add_library(HoroNetworkInputHistory STATIC runtime/networking/NetworkInputHistory.cpp)
target_sources(HoroNetworkInputHistory PRIVATE runtime/networking/NetworkPredictionDiagnostics.cpp)
add_library(HoroEngine::NetworkInputHistory ALIAS HoroNetworkInputHistory)
target_compile_features(HoroNetworkInputHistory PUBLIC cxx_std_20)
target_link_libraries(HoroNetworkInputHistory PUBLIC HoroEngine::NetworkApi HoroEngine::Input)

if(HORO_BUILD_PHYSICS_NATIVE)
    add_library(HoroNetworkPhysicsPrediction STATIC runtime/networking/NetworkPhysicsPrediction.cpp)
    add_library(HoroEngine::NetworkPhysicsPrediction ALIAS HoroNetworkPhysicsPrediction)
    target_compile_features(HoroNetworkPhysicsPrediction PUBLIC cxx_std_20)
    target_link_libraries(HoroNetworkPhysicsPrediction PUBLIC HoroEngine::NetworkInputHistory HoroEngine::Physics)
endif()

add_library(HoroNetworkRuntime STATIC
        runtime/networking/NetworkAdmissionController.cpp
        runtime/networking/NetworkAdmissionPeer.cpp
        runtime/networking/NetworkAdmissionNegotiation.cpp
        runtime/networking/NetworkAdmissionActivation.cpp
        runtime/networking/NetworkAdmissionWire.cpp
        runtime/networking/AdmissionProtection.cpp
        runtime/networking/InboundMessageDispatcher.cpp
        runtime/networking/NetworkModeComposition.cpp
        runtime/networking/NetworkModeTravel.cpp
        runtime/networking/NetworkWorldBinding.cpp
        runtime/networking/NetworkPrefabLifecycle.cpp
        runtime/networking/NetworkAuthoredScenePage.cpp
        runtime/networking/NetworkInitialStateStream.cpp
        runtime/networking/NetworkWorldBindingController.cpp
        runtime/networking/NetworkWorldBindingPeer.cpp
        runtime/networking/NetworkWorldBindingAuthored.cpp
        runtime/networking/NetworkWorldBindingInitial.cpp
        runtime/networking/NetworkWorldBindingStateUpdate.cpp
        runtime/networking/NetworkWorldBindingOwnership.cpp
        runtime/networking/NetworkWorldBindingPrefab.cpp
        runtime/networking/NetworkWorldBindingTravel.cpp
        runtime/networking/NetworkWorldOccurrenceIssuer.cpp
        runtime/networking/NetworkModeWorldState.cpp
        runtime/networking/NetworkModeWorldAuthored.cpp
        runtime/networking/NetworkModeWorldInitial.cpp
        runtime/networking/NetworkDiagnostics.cpp
        runtime/networking/AuthenticationSessionAdapter.cpp
        runtime/networking/HandshakeNegotiation.cpp
        runtime/networking/NetworkObjectMapping.cpp
        runtime/networking/NetworkTickAlignment.cpp
        runtime/networking/ReplicationInterest.cpp
        runtime/networking/RemotePresentationBuffer.cpp
        runtime/networking/SpatialInterest.cpp
        runtime/networking/ReplicationWorldBudget.cpp
        runtime/networking/ReplicationScheduler.cpp
        runtime/networking/InterestPolicy.cpp
        runtime/networking/ReplicationDormancy.cpp
        runtime/networking/LocalCorrectionPresentation.cpp
        runtime/networking/ReplicationInspection.cpp
        runtime/networking/PeerSessionLifecycle.cpp
        runtime/networking/NetworkGameSession.cpp
        runtime/networking/NetworkPlayerHandoff.cpp
        runtime/networking/NetworkPlayerRoster.cpp
        runtime/networking/ReplicationWorldLifecycle.cpp
        runtime/networking/ReplicationStateCapture.cpp
        runtime/networking/ReplicationCapturePreparation.cpp
        runtime/networking/ReplicationCaptureWriter.cpp
        runtime/networking/ReplicationStateCodec.cpp
        runtime/networking/ReplicationInitialState.cpp
        runtime/networking/ReplicationSnapshotHistory.cpp
        runtime/networking/ReplicationStateEncode.cpp
        runtime/networking/ReplicationStateDecode.cpp
        runtime/networking/SceneReplicationCommitSource.cpp
        runtime/networking/ReplicationInboundApply.cpp
        runtime/networking/SceneReplicationApplyOwner.cpp
        runtime/networking/RpcGameplayDispatch.cpp
        runtime/networking/RpcGameplayDispatchReceive.cpp
        runtime/networking/RpcGameplayDispatchGameplay.cpp
        runtime/networking/RpcGameplayDispatchPolicy.cpp
)
add_library(HoroEngine::NetworkRuntime ALIAS HoroNetworkRuntime)
target_compile_features(HoroNetworkRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroNetworkRuntime PUBLIC HoroEngine::NetworkApi HoroEngine::NetworkTransportPolicy HoroEngine::RuntimeScene HoroEngine::Runtime HoroEngine::Security
    HoroEngine::AssetIdentity)

# Host composition sees only these two non-installed headers, never the source root.
set(HORO_NETWORK_MODE_HOST_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/network_mode_host_headers")
file(MAKE_DIRECTORY "${HORO_NETWORK_MODE_HOST_HEADERS}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/runtime/networking/NetworkWorldBindingController.h" "${HORO_NETWORK_MODE_HOST_HEADERS}/NetworkWorldBindingController.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/runtime/networking/NetworkModeHostAccess.h" "${HORO_NETWORK_MODE_HOST_HEADERS}/NetworkModeHostAccess.h")
add_library(HoroNetworkModeHostInternal INTERFACE)
target_include_directories(HoroNetworkModeHostInternal INTERFACE "${HORO_NETWORK_MODE_HOST_HEADERS}")
target_link_libraries(HoroNetworkModeHostInternal INTERFACE HoroEngine::NetworkRuntime)

add_library(HoroNetworkHistoricalQuery STATIC runtime/networking/ServerHistoricalQuery.cpp)
add_library(HoroEngine::NetworkHistoricalQuery ALIAS HoroNetworkHistoricalQuery)
target_compile_features(HoroNetworkHistoricalQuery PUBLIC cxx_std_20)
target_link_libraries(HoroNetworkHistoricalQuery PUBLIC HoroEngine::NetworkRuntime HoroEngine::NetworkInputHistory)

add_library(HoroNetworkStreamingInterest STATIC runtime/networking/StreamingInterest.cpp)
add_library(HoroEngine::NetworkStreamingInterest ALIAS HoroNetworkStreamingInterest)
target_compile_features(HoroNetworkStreamingInterest PUBLIC cxx_std_20)
target_link_libraries(HoroNetworkStreamingInterest PUBLIC HoroEngine::NetworkRuntime HoroEngine::WorldStreaming)

add_library(HoroPlayTopologyApplication STATIC
        application/network/PlayPreviewWorkspace.cpp
        application/network/PlayPreviewSession.cpp
        application/network/PlayTopology.cpp
        application/network/PlayTopologyCodec.cpp
        application/network/PlayTopologyStore.cpp)
add_library(HoroEngine::PlayTopologyApplication ALIAS HoroPlayTopologyApplication)
target_compile_features(HoroPlayTopologyApplication PUBLIC cxx_std_20)
target_link_libraries(HoroPlayTopologyApplication PUBLIC HoroEngine::Foundation HoroEngine::NetworkApi
        PRIVATE HoroEngine::Platform nlohmann_json::nlohmann_json)

include(application/network/DebuggerTargets.cmake)

add_library(HoroNetworkSchemaRelease STATIC
    application/network/NetworkSchemaRelease.cpp
    application/network/NetworkServerRelease.cpp)
add_library(HoroEngine::NetworkSchemaRelease ALIAS HoroNetworkSchemaRelease)
target_compile_features(HoroNetworkSchemaRelease PUBLIC cxx_std_20)
target_link_libraries(HoroNetworkSchemaRelease PUBLIC HoroEngine::NetworkApi HoroEngine::ReleaseVerification
    PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroGameplayNavigationIntegration STATIC
        gameplay/runtime/GameplayFormation.cpp
        gameplay/runtime/GameplayFormationMovement.cpp
        gameplay/runtime/GameplayFormationResolution.cpp
        gameplay/runtime/GameplayNavigationContext.cpp)
add_library(HoroEngine::GameplayNavigationIntegration ALIAS HoroGameplayNavigationIntegration)
target_compile_features(HoroGameplayNavigationIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayNavigationIntegration PUBLIC HoroEngine::NavigationRuntime)

add_library(HoroBehaviorRegistry STATIC gameplay/runtime/BehaviorRegistry.cpp)
add_library(HoroEngine::BehaviorRegistry ALIAS HoroBehaviorRegistry)
target_compile_features(HoroBehaviorRegistry PUBLIC cxx_std_20)
target_link_libraries(HoroBehaviorRegistry PUBLIC HoroEngine::GameplaySceneContracts)

add_library(HoroGameplayRuntime STATIC
        gameplay/runtime/BehaviorLifecycleCodec.cpp
        gameplay/runtime/BehaviorRuntimeRestore.cpp
        gameplay/runtime/BehaviorRuntimeRestoreInstances.cpp
        gameplay/runtime/GameplayLifecyclePersistence.cpp
        gameplay/runtime/GameplayRestoreReferences.cpp
        gameplay/runtime/BehaviorRuntime.cpp
        gameplay/runtime/BehaviorRuntimeState.h
        gameplay/runtime/SaveGameplayPersistence.cpp
        gameplay/runtime/GameplayRegistrationRuntimeDetail.h
        gameplay/runtime/GameplayRuntimeInvocation.h
        gameplay/runtime/GameplayRuntimeInvocation.cpp
        gameplay/runtime/GameplayRuntimeValidation.h
        gameplay/runtime/GameplayRuntimeValidation.cpp
        gameplay/runtime/GameplayServiceRuntime.cpp
        gameplay/runtime/GameplaySystemRuntime.cpp
        gameplay/runtime/GameplaySystemDispatch.cpp
)
add_library(HoroEngine::GameplayRuntime ALIAS HoroGameplayRuntime)
target_compile_features(HoroGameplayRuntime PUBLIC cxx_std_20)
target_include_directories(HoroGameplayRuntime PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(HoroGameplayRuntime
    PUBLIC HoroEngine::BehaviorRegistry HoroEngine::GameplayApi HoroEngine::RuntimeScene HoroEngine::Runtime
    PRIVATE HoroEngine::GameplayNavigationIntegration HoroEngine::RuntimeUiCore)

add_library(HoroGameplayArtifactValidationInternal STATIC gameplay/module/GameModuleArtifactValidation.cpp)
target_compile_features(HoroGameplayArtifactValidationInternal PUBLIC cxx_std_20)
set(_horo_gameplay_validation_headers "${CMAKE_CURRENT_BINARY_DIR}/gameplay_artifact_validation_headers")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/gameplay/module/GameModuleArtifactValidation.h"
    "${_horo_gameplay_validation_headers}/GameModuleArtifactValidation.h")
target_include_directories(HoroGameplayArtifactValidationInternal PUBLIC "$<BUILD_INTERFACE:${_horo_gameplay_validation_headers}>")
target_link_libraries(HoroGameplayArtifactValidationInternal PUBLIC HoroEngine::GameplayApi PRIVATE HoroEngine::Platform)

add_library(HoroGameplayModuleHost STATIC
    gameplay/module/GameModuleRetirement.cpp
        gameplay/module/GameModuleHostDetail.h
        gameplay/module/GameModuleHostAccess.cpp
        gameplay/module/GameModuleHostLifecycle.cpp
        gameplay/module/GameModuleHost.cpp
        gameplay/module/GameModuleHostShadowCopy.cpp
)
add_library(HoroEngine::GameplayModuleHost ALIAS HoroGameplayModuleHost)
target_compile_features(HoroGameplayModuleHost PUBLIC cxx_std_20)
target_include_directories(HoroGameplayModuleHost PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(HoroGameplayModuleHost PUBLIC HoroEngine::GameplayRuntime
    PRIVATE HoroGameplayArtifactValidationInternal HoroEngine::Platform HoroEngine::GameplayNavigationIntegration HoroEngine::RuntimeUiCore)

add_library(HoroGameplayLua STATIC
    gameplay/lua/LuaPerceptionSense.cpp
    gameplay/lua/LuaDecisionNode.cpp
        gameplay/lua/LuaBehavior.cpp
        gameplay/lua/LuaVfxBinding.cpp
        gameplay/lua/LuaAnimationBinding.cpp
        gameplay/lua/LuaBehaviorSandbox.cpp
        gameplay/lua/LuaBehaviorSandbox.h
        gameplay/lua/LuaBehaviorMetadata.cpp
        gameplay/lua/LuaReplicationDeclaration.cpp
        gameplay/lua/LuaPhysicsBinding.cpp
        gameplay/lua/LuaCharacterBinding.cpp
        gameplay/lua/LuaCharacterCommand.cpp
        gameplay/lua/LuaCharacterBinding.h
        gameplay/lua/LuaNavigationBinding.cpp
        gameplay/lua/LuaRuntimeUiBinding.cpp
        gameplay/lua/LuaRuntimeUiBinding.h
        gameplay/lua/LuaRuntimeUiValues.cpp
        gameplay/lua/LuaRuntimeUiValues.h
        gameplay/lua/LuaRuntimeUiProtected.h
        gameplay/lua/LuaRuntimeUiTransport.h
        gameplay/lua/LuaRuntimeUiObservation.cpp
)

# Non-installed fault-injection boundary: only the protected Runtime UI marshalling headers are staged.
if(BUILD_TESTING)
    add_library(HoroRuntimeUiLuaTestingInternal INTERFACE)
    set(_horo_ui_lua_test_headers "${CMAKE_CURRENT_BINARY_DIR}/runtime_ui_lua_testing")
    file(MAKE_DIRECTORY "${_horo_ui_lua_test_headers}")
    foreach(header LuaRuntimeUiBinding.h LuaRuntimeUiValues.h LuaRuntimeUiProtected.h LuaNavigationBinding.h)
        horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/gameplay/lua/${header}" "${_horo_ui_lua_test_headers}/${header}")
    endforeach()
    target_include_directories(HoroRuntimeUiLuaTestingInternal INTERFACE "${_horo_ui_lua_test_headers}")
    target_link_libraries(HoroRuntimeUiLuaTestingInternal INTERFACE HoroEngine::GameplayLua HoroEngine::RuntimeUiCore HoroEngine::GameplayNavigationIntegration HoroThirdParty::Lua)
endif()

include(application/gameplay/BuildContractsTargets.cmake)

add_library(HoroGameplayBuildRequest STATIC application/gameplay/GameplayBuildRequest.cpp)
add_library(HoroEngine::GameplayBuildRequest ALIAS HoroGameplayBuildRequest)
target_compile_features(HoroGameplayBuildRequest PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayBuildRequest PUBLIC HoroEngine::Foundation)

add_library(HoroGameplayBuildInputs STATIC
        application/gameplay/GameplayBuildLibraries.cpp
        application/gameplay/GameplayBuildInputs.cpp
        application/gameplay/GameplayBuildInvocation.cpp)
add_library(HoroEngine::GameplayBuildInputs ALIAS HoroGameplayBuildInputs)
target_compile_features(HoroGameplayBuildInputs PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayBuildInputs
        PUBLIC HoroEngine::GameplayBuildRequest
        PRIVATE HoroEngine::GameplayBuildFingerprint HoroEngine::PackageSecurity HoroEngine::Platform nlohmann_json::nlohmann_json)

add_library(HoroGameplayTestService STATIC application/gameplay/GameplayTestService.cpp)
add_library(HoroEngine::GameplayTestService ALIAS HoroGameplayTestService)
target_compile_features(HoroGameplayTestService PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayTestService
        PUBLIC HoroEngine::GameplayBuildContracts HoroEngine::GameplayBuildInputs
        PRIVATE HoroEngine::Platform)

add_library(HoroGameplayBuild STATIC
        application/gameplay/GameplayBuildLibraryStaging.cpp
        application/gameplay/CompilerDiagnosticParser.cpp
        application/gameplay/GameplayBuildService.cpp)
add_library(HoroEngine::GameplayBuild ALIAS HoroGameplayBuild)
target_compile_features(HoroGameplayBuild PUBLIC cxx_std_20)
target_include_directories(HoroGameplayBuild PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(HoroGameplayBuild
        PUBLIC HoroEngine::Foundation HoroEngine::GameplayBuildContracts HoroEngine::GameplayBuildInputs HoroEngine::GameplayTestService
        PRIVATE HoroEngine::GameplayBuildFingerprint HoroEngine::PackageSecurity HoroEngine::Platform
            HoroGameplayArtifactValidationInternal HoroPackageContentStagingInternal nlohmann_json::nlohmann_json)
add_library(HoroEngine::GameplayLua ALIAS HoroGameplayLua)
target_compile_features(HoroGameplayLua PUBLIC cxx_std_20)
target_include_directories(HoroGameplayLua PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(HoroGameplayLua PRIVATE HoroEngine::GameplayNavigationIntegration)
target_link_libraries(HoroGameplayLua
        PUBLIC HoroEngine::GameplayRuntime
        PRIVATE HoroEngine::RuntimeUiCore
        PRIVATE HoroThirdParty::Lua nlohmann_json::nlohmann_json
)

include(cmake/AssetRuntimeTargets.cmake)

include(cmake/AssetPreviewContractTargets.cmake)
include(cmake/AssetContributionTargets.cmake)
include(cmake/AssetCookInputTargets.cmake)
include(cmake/AssetCookResultTargets.cmake)

add_library(HoroAssetCore STATIC
        runtime/assets/package/AssetArchiveCookGeneration.cpp
        runtime/assets/cooker/builtin/HeadlessMeshCooker.cpp
        runtime/assets/cooker/AssetCookOutput.cpp
        runtime/assets/cooker/AssetCookOperationScope.cpp
        runtime/assets/cooker/AssetCookOperationScope.h
        runtime/assets/cooker/AssetCookStoragePaths.cpp
        runtime/assets/cooker/AssetCookStorageRead.cpp
        runtime/assets/cooker/AssetCookStorageRecovery.cpp
        runtime/assets/cooker/AssetCookService.cpp
        runtime/assets/cooker/AssetCookPreparation.cpp
        runtime/assets/cooker/AssetCookTransaction.cpp
)
add_library(HoroEngine::AssetCore ALIAS HoroAssetCore)
target_compile_features(HoroAssetCore PUBLIC cxx_std_20)
target_link_libraries(HoroAssetCore
        PUBLIC HoroEngine::AssetRuntime HoroEngine::AssetSourcePublication HoroEngine::AssetCookCache HoroEngine::AssetCookInputs
            HoroEngine::AssetCookResultTypes
        PRIVATE nlohmann_json::nlohmann_json)

include(cmake/AssetSourceToolingTargets.cmake)

add_library(HoroBuiltinMeshImporters STATIC
        runtime/assets/importer/builtin/obj_mesh/ObjMeshImporter.cpp
        runtime/assets/importer/builtin/obj_mesh/ObjMeshPreviewProvider.cpp
        runtime/assets/importer/builtin/fbx_mesh/FbxMeshImporter.cpp
        runtime/assets/importer/builtin/fbx_mesh/FbxMeshParser.cpp
        runtime/assets/importer/builtin/fbx_mesh/PreFracturedFbxParser.cpp
)
add_library(HoroEngine::BuiltinMeshImporters ALIAS HoroBuiltinMeshImporters)
set_target_properties(HoroBuiltinMeshImporters PROPERTIES EXPORT_NAME BuiltinMeshImporters)
target_compile_features(HoroBuiltinMeshImporters PUBLIC cxx_std_20)
target_link_libraries(HoroBuiltinMeshImporters
        PUBLIC HoroEngine::AssetImporterCatalog
        PRIVATE HoroEngine::AssetRuntime HoroThirdParty::Ufbx)
target_include_directories(HoroBuiltinMeshImporters PRIVATE
        "$<TARGET_PROPERTY:HoroAssetDiagnosticsInternal,INTERFACE_INCLUDE_DIRECTORIES>")

add_library(HoroAssets INTERFACE)
add_library(HoroEngine::Assets ALIAS HoroAssets)
target_link_libraries(HoroAssets INTERFACE
        HoroEngine::AssetCore HoroEngine::AssetImportOperations HoroEngine::AssetPreviewService HoroEngine::BuiltinMeshImporters)
target_include_directories(HoroAssetCore PRIVATE
        "$<TARGET_PROPERTY:HoroPlatformFileApiPathInternal,INTERFACE_INCLUDE_DIRECTORIES>"
        "$<TARGET_PROPERTY:HoroAssetDiagnosticsInternal,INTERFACE_INCLUDE_DIRECTORIES>")
target_link_libraries(HoroRuntimeSceneCore PUBLIC HoroEngine::AssetRuntime)

target_link_libraries(HoroRuntimeSceneCore PUBLIC HoroEngine::PhysicsModel)

add_library(HoroAudioSceneExtraction STATIC runtime/scene/AudioSceneExtraction.cpp)
add_library(HoroEngine::AudioSceneExtraction ALIAS HoroAudioSceneExtraction)
target_compile_features(HoroAudioSceneExtraction PUBLIC cxx_std_20)
target_link_libraries(HoroAudioSceneExtraction PUBLIC HoroEngine::AudioSceneModel HoroEngine::RuntimeSceneCore)

include(audio/CoreTargets.cmake)

add_library(HoroAudioImport STATIC
        audio/import/AudioSourceImporter.cpp
        audio/import/AudioSourceAnalysis.cpp
        audio/import/AudioSourceAnalysis.h
        audio/import/AudioSourceProbeDetail.inl
)
add_library(HoroEngine::AudioImport ALIAS HoroAudioImport)
target_compile_features(HoroAudioImport PUBLIC cxx_std_20)
target_link_libraries(HoroAudioImport
        PUBLIC HoroEngine::AudioApi
        PRIVATE HoroThirdParty::Miniaudio HoroThirdParty::Ebur128
)

add_library(HoroAudioCook STATIC
        audio/cook/AudioCookProfile.cpp
        audio/cook/AudioCooker.cpp
        audio/cook/AudioCookInspector.cpp
        audio/cook/AudioCookedStreamSource.cpp
)
add_library(HoroEngine::AudioCook ALIAS HoroAudioCook)
target_compile_features(HoroAudioCook PUBLIC cxx_std_20)
target_link_libraries(HoroAudioCook PUBLIC HoroEngine::AudioImport HoroEngine::AssetCatalog HoroEngine::AssetRuntime)

# Build-tree-only contract shared privately by Audio control and concrete backend adapters.
include(audio/BackendSupportTargets.cmake)

if(HORO_BUILD_AUDIO_PIPEWIRE)
    add_library(HoroAudioNativeRuntime STATIC
            audio/backend/native/NativeAudioBackend.cpp
            audio/backend/native/NativeAudioNegotiation.cpp)
    target_compile_features(HoroAudioNativeRuntime PUBLIC cxx_std_20)
    target_include_directories(HoroAudioNativeRuntime PUBLIC
            "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/audio/backend/native/include>")
    target_link_libraries(HoroAudioNativeRuntime PUBLIC HoroAudioBackendContract PRIVATE HoroAudioWatchdog)

    find_package(Threads REQUIRED)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(HORO_PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3>=1.0)
    add_library(HoroAudioPipeWire STATIC audio/backend/pipewire/PipeWireAudioBackend.cpp)
    target_compile_features(HoroAudioPipeWire PUBLIC cxx_std_20)
    target_compile_definitions(HoroAudioPipeWire PRIVATE _GNU_SOURCE)
    target_include_directories(HoroAudioPipeWire PUBLIC
            "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/audio/backend/pipewire/include>")
    target_link_libraries(HoroAudioPipeWire PUBLIC HoroAudioNativeRuntime PRIVATE
            PkgConfig::HORO_PIPEWIRE nlohmann_json::nlohmann_json Threads::Threads)
endif()

if(HORO_BUILD_AUDIO_SDL3)
    add_library(HoroAudioSdl3 STATIC
            audio/backend/sdl3/Sdl3AudioBackend.cpp
            audio/backend/sdl3/Sdl3CaptureStream.cpp
    )
    add_library(HoroEngine::AudioSdl3 ALIAS HoroAudioSdl3)
    target_compile_features(HoroAudioSdl3 PUBLIC cxx_std_20)
    target_include_directories(HoroAudioSdl3 PUBLIC
            "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/audio/backend/sdl3/include>")
    target_link_libraries(HoroAudioSdl3
            PUBLIC HoroAudioBackendContract HoroEngine::AudioCommands HoroAudioCaptureBuffer
            PRIVATE HoroAudioWatchdog HoroEngine::SecureMemory ${HORO_SDL3_TARGET})
    if(WIN32)
        target_sources(HoroAudioSdl3 PRIVATE audio/backend/sdl3/Sdl3WindowsCaptureDefaults.cpp)
        target_link_libraries(HoroAudioSdl3 PRIVATE ole32)
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        set(_HORO_SDL3_MAC_CAPTURE_SOURCE audio/backend/sdl3/Sdl3MacCapturePermission.mm)
        set_source_files_properties(${_HORO_SDL3_MAC_CAPTURE_SOURCE} PROPERTIES
                LANGUAGE CXX COMPILE_OPTIONS "-x;objective-c++")
        target_sources(HoroAudioSdl3 PRIVATE ${_HORO_SDL3_MAC_CAPTURE_SOURCE})
        target_compile_definitions(HoroAudioSdl3 PRIVATE HORO_SDL3_MAC_CAPTURE_PERMISSION=1)
        target_link_libraries(HoroAudioSdl3 PRIVATE "-framework AVFoundation" "-framework Security")
    endif()
endif()

add_library(HoroAudioOffline STATIC
        audio/backend/offline/OfflineAudioRender.cpp
        audio/backend/offline/OfflineMixerSession.cpp)
target_compile_features(HoroAudioOffline PUBLIC cxx_std_20)
target_include_directories(HoroAudioOffline PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/audio/backend/offline/include>")
target_link_libraries(HoroAudioOffline PUBLIC HoroAudioBackendContract HoroEngine::AudioVoiceRender)

add_library(HoroApplicationAudioExport STATIC
        application/audio_export/OfflineAudioExport.cpp
        application/audio_export/WaveEncoding.cpp
        application/audio_export/AudioRecording.cpp)
target_compile_features(HoroApplicationAudioExport PUBLIC cxx_std_20)
target_include_directories(HoroApplicationAudioExport PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/application/audio_export/include>")
target_link_libraries(HoroApplicationAudioExport
        PUBLIC HoroAudioOffline HoroAudioCaptureBuffer HoroEngine::Foundation HoroEngine::ProjectAssetImportApplication
        PRIVATE HoroEngine::AudioImport HoroEngine::SecureMemory)

include(audio/FrontendTargets.cmake)

include(physics/CollisionTargets.cmake)

include(physics/RuntimeTargets.cmake)

add_library(HoroGameplayPhysicsIntegration STATIC gameplay/runtime/GameplayPhysicsContext.cpp)
add_library(HoroEngine::GameplayPhysicsIntegration ALIAS HoroGameplayPhysicsIntegration)
target_compile_features(HoroGameplayPhysicsIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayPhysicsIntegration PUBLIC HoroEngine::GameplayApi HoroEngine::Physics)
target_link_libraries(HoroGameplayRuntime PRIVATE HoroEngine::GameplayPhysicsIntegration)
target_link_libraries(HoroGameplayRuntime PRIVATE HoroEngine::PrefabRuntime)
target_link_libraries(HoroGameplayModuleHost PRIVATE HoroEngine::GameplayPhysicsIntegration)
target_link_libraries(HoroGameplayLua PRIVATE HoroEngine::GameplayPhysicsIntegration)
add_library(HoroGameplayCharacterIntegration STATIC gameplay/runtime/GameplayCharacterContext.cpp)
add_library(HoroEngine::GameplayCharacterIntegration ALIAS HoroGameplayCharacterIntegration)
target_compile_features(HoroGameplayCharacterIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayCharacterIntegration PUBLIC HoroEngine::GameplayPhysicsIntegration)
target_link_libraries(HoroGameplayRuntime PRIVATE HoroEngine::GameplayCharacterIntegration)
target_link_libraries(HoroGameplayModuleHost PRIVATE HoroEngine::GameplayCharacterIntegration)
target_link_libraries(HoroGameplayLua PRIVATE HoroEngine::GameplayCharacterIntegration)

# Portable Project catalogue authority; solver activation remains outside this target.
add_library(HoroProjectSurfaceSettings STATIC
        application/project/ProjectSurfaceSettings.cpp
        application/project/ProjectSurfaceSettingsCodec.cpp
        application/project/ProjectSurfaceSettingsLoad.cpp
)
add_library(HoroEngine::ProjectSurfaceSettings ALIAS HoroProjectSurfaceSettings)
target_compile_features(HoroProjectSurfaceSettings PUBLIC cxx_std_20)
target_link_libraries(HoroProjectSurfaceSettings
        PUBLIC HoroEngine::PhysicsModel HoroEngine::AssetSourcePublication
        PRIVATE HoroFoundationJsonInternal nlohmann_json::nlohmann_json)

# Project owns authored collision policy; Physics receives only validated immutable captures.
add_library(HoroProjectCollisionSettings STATIC
        application/project/ProjectCollisionSettings.cpp
        application/project/ProjectCollisionSettingsCodec.cpp
        application/project/ProjectCollisionSchemaCodec.cpp
        application/project/ProjectCollisionSettingsLoad.cpp
)
add_library(HoroEngine::ProjectCollisionSettings ALIAS HoroProjectCollisionSettings)
target_compile_features(HoroProjectCollisionSettings PUBLIC cxx_std_20)
target_link_libraries(HoroProjectCollisionSettings
        PUBLIC HoroEngine::PhysicsModel HoroEngine::AssetSourcePublication
        PRIVATE HoroFoundationJsonInternal nlohmann_json::nlohmann_json)

# A single production-only header; no broad Physics source root or installed SDK surface.
set(_horo_character_scene_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/character-scene")
file(MAKE_DIRECTORY "${_horo_character_scene_headers}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/physics/internal/CharacterScenePlacement.h" "${_horo_character_scene_headers}/CharacterScenePlacement.h")
add_library(HoroCharacterScenePlacementInternal INTERFACE)
target_include_directories(HoroCharacterScenePlacementInternal INTERFACE "$<BUILD_INTERFACE:${_horo_character_scene_headers}>")
target_link_libraries(HoroCharacterScenePlacementInternal INTERFACE HoroEngine::Physics)

add_library(HoroPhysicsSceneIntegration STATIC
        physics/scene/publication/PhysicsCellAttachments.cpp
        physics/PhysicsSceneActivation.cpp
        physics/scene/publication/PhysicsSceneStructural.cpp
        physics/scene/activation/PhysicsSceneActivationPlan.cpp
        physics/scene/publication/PhysicsSceneSurfaceProjection.cpp
        physics/scene/activation/CharacterSceneActivationPlan.cpp
        physics/scene/activation/PhysicsSceneActivationCapabilities.cpp
        physics/scene/activation/PhysicsSceneActivationLifecycle.cpp)
add_library(HoroEngine::PhysicsSceneIntegration ALIAS HoroPhysicsSceneIntegration)
target_compile_features(HoroPhysicsSceneIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroPhysicsSceneIntegration PUBLIC HoroEngine::Physics HoroEngine::RuntimeScene HoroEngine::SceneCellPayload
        PRIVATE HoroCharacterScenePlacementInternal)

# A separate application-only lifetime borrow; never installed/exported with the Gameplay SDK.
set(_horo_physics_scene_host_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/physics-scene-host")
file(MAKE_DIRECTORY "${_horo_physics_scene_host_headers}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/physics/internal/PhysicsSceneHostAccess.h"
    "${_horo_physics_scene_host_headers}/PhysicsSceneHostAccess.h")
add_library(HoroPhysicsSceneHostInternal INTERFACE)
target_include_directories(HoroPhysicsSceneHostInternal INTERFACE "$<BUILD_INTERFACE:${_horo_physics_scene_host_headers}>")
target_link_libraries(HoroPhysicsSceneHostInternal INTERFACE HoroEngine::PhysicsSceneIntegration)

add_library(HoroCharacterInput STATIC runtime/character/input/DesiredMotionAdapter.cpp)
add_library(HoroEngine::CharacterInput ALIAS HoroCharacterInput)
target_compile_features(HoroCharacterInput PUBLIC cxx_std_20)
target_link_libraries(HoroCharacterInput PUBLIC HoroEngine::Input HoroEngine::Physics)

include(runtime/ai/CoreTargets.cmake)
include(runtime/ai/InspectionTypesTargets.cmake)

target_link_libraries(HoroRuntimeSceneCore PUBLIC HoroEngine::AISceneModel)

include(application/ai/DecisionErrorTargets.cmake)

add_library(HoroDecisionGraphSourceReader STATIC application/ai/DecisionGraphSourceReader.cpp)
target_compile_features(HoroDecisionGraphSourceReader PUBLIC cxx_std_20)
target_link_libraries(HoroDecisionGraphSourceReader
    PUBLIC HoroEngine::AI
    PRIVATE HoroDecisionCookErrors HoroEngine::AssetCore)

add_library(HoroDecisionCookHost STATIC
        application/ai/BlackboardUsageReview.cpp
        application/ai/BlackboardUsageSceneSources.cpp
        application/ai/DecisionAssetCookHost.cpp
        application/ai/DecisionCookCapture.cpp
        application/ai/DecisionCookCatalog.cpp
        application/ai/DecisionCookPrepare.cpp
        application/ai/DecisionCookState.h
)
add_library(HoroEngine::DecisionCookHost ALIAS HoroDecisionCookHost)
target_compile_features(HoroDecisionCookHost PUBLIC cxx_std_20)
target_link_libraries(HoroDecisionCookHost
        PUBLIC HoroDecisionCookErrors HoroDecisionGraphSourceReader HoroEngine::AI HoroEngine::AssetCore HoroEngine::SceneSourceModel
        PRIVATE HoroEngine::ProjectMutationGuard HoroEngine::SceneSource HoroEngine::SceneRuntimeConversion HoroEngine::PrefabAuthoring
                HoroEngine::ProjectCompatibility HoroEngine::PrefabProjectSettings
)

add_library(HoroAISceneIntegration STATIC
        runtime/ai/integration/AIRuntimeCapability.cpp
        runtime/ai/integration/AISceneActivation.cpp
        runtime/ai/integration/AISceneStructural.cpp
        runtime/ai/integration/AISceneRestore.cpp
        runtime/ai/integration/AISceneDecisionReservation.cpp
        runtime/ai/integration/AISceneInspection.cpp
        runtime/ai/integration/AIScenePerceptionSource.cpp
        runtime/ai/integration/PerceptionSenseScene.cpp
        runtime/ai/integration/EnvironmentQueryContexts.cpp
    runtime/ai/integration/EnvironmentQueryGenerators.cpp
    runtime/ai/integration/EnvironmentQueryExecution.cpp
    runtime/ai/integration/DecisionQueryTask.cpp
    runtime/ai/integration/EnvironmentQueryCache.cpp
    runtime/ai/integration/EnvironmentQueryOwnerSource.cpp
    runtime/ai/integration/EnvironmentQueryPerception.cpp
        runtime/ai/integration/PerceptionSpatialBroadphase.cpp)
add_library(HoroEngine::AISceneIntegration ALIAS HoroAISceneIntegration)
target_compile_features(HoroAISceneIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroAISceneIntegration PUBLIC HoroEngine::AI HoroEngine::AIInspectionTypes HoroEngine::RuntimeSceneCore)
target_include_directories(HoroAISceneIntegration PRIVATE
    "$<TARGET_PROPERTY:HoroAIBuiltinQuerySourcePropertiesInternal,INTERFACE_INCLUDE_DIRECTORIES>"
    "$<TARGET_PROPERTY:HoroAIQueryCacheStorageInternal,INTERFACE_INCLUDE_DIRECTORIES>")

add_library(HoroAISaveIntegration STATIC runtime/ai/save/AISaveCapture.cpp)
add_library(HoroEngine::AISaveIntegration ALIAS HoroAISaveIntegration)
target_compile_features(HoroAISaveIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroAISaveIntegration PUBLIC HoroEngine::AISceneIntegration HoroEngine::Runtime HoroEngine::RuntimeScene)

# Explicit gameplay composition above the AI scene owner; core AI never depends on Gameplay or Extensions.
add_library(HoroGameplayAiIntegration STATIC gameplay/GameplayAiContext.cpp gameplay/TacticalCover.cpp)
add_library(HoroEngine::GameplayAiIntegration ALIAS HoroGameplayAiIntegration)
target_compile_features(HoroGameplayAiIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayAiIntegration PUBLIC HoroEngine::GameplayApi HoroEngine::AISceneIntegration HoroEngine::GameplayAnimationApi)
target_link_libraries(HoroGameplayModuleHost PRIVATE HoroEngine::GameplayAiIntegration)

add_library(HoroAISightIntegration STATIC
    runtime/ai/integration/PerceptionSight.cpp
    runtime/ai/integration/EnvironmentQueryPhysics.cpp)
add_library(HoroEngine::AISightIntegration ALIAS HoroAISightIntegration)
target_compile_features(HoroAISightIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroAISightIntegration PUBLIC HoroEngine::AISceneIntegration HoroEngine::Physics)

# Explicit tactical Navigation composition keeps the AI core independent of Navigation owners.
add_library(HoroAINavigationIntegration STATIC
    runtime/ai/integration/EnvironmentQueryNavigation.cpp
    runtime/ai/integration/AINavigationIntentDispatch.cpp
    runtime/ai/integration/AINavigationRestore.cpp
    runtime/ai/integration/AINavigationMovementTask.cpp)
add_library(HoroEngine::AINavigationIntegration ALIAS HoroAINavigationIntegration)
target_compile_features(HoroAINavigationIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroAINavigationIntegration PUBLIC HoroEngine::AISceneIntegration HoroEngine::NavigationRuntime)

add_library(HoroGameplayPerceptionIntegration STATIC gameplay/runtime/PerceptionEventSource.cpp)
add_library(HoroEngine::GameplayPerceptionIntegration ALIAS HoroGameplayPerceptionIntegration)
target_compile_features(HoroGameplayPerceptionIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayPerceptionIntegration PUBLIC HoroEngine::AISceneIntegration HoroEngine::NetworkRuntime HoroEngine::Runtime)

include(runtime/animation/ModelTargets.cmake)

add_library(HoroAnimationEditorModel STATIC editor/animation/AnimationPreviewSession.cpp)
add_library(HoroEngine::AnimationEditorModel ALIAS HoroAnimationEditorModel)
target_compile_features(HoroAnimationEditorModel PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationEditorModel PUBLIC HoroEngine::AnimationApi)

include(runtime/animation/RuntimeTargets.cmake)

include(runtime/animation/CodecTargets.cmake)

add_library(HoroAnimationAssetCook STATIC
        runtime/animation/cook/AnimationAssetCook.cpp
        runtime/animation/cook/AnimationAssetCookPreparation.cpp
        runtime/animation/cook/AnimationAssetCookProjection.cpp)
add_library(HoroEngine::AnimationAssetCook ALIAS HoroAnimationAssetCook)
target_compile_features(HoroAnimationAssetCook PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationAssetCook
        PUBLIC HoroEngine::AnimationAssetSourceCodec HoroEngine::AssetCore
        PRIVATE HoroEngine::AnimationApi HoroEngine::AnimationGraphSourceCodec HoroEngine::AnimationCookedAssets
                HoroAnimationSourceCodecInternal HoroAnimationClipPayloadBindingInternal nlohmann_json::nlohmann_json)

add_library(HoroAnimationSceneIntegration STATIC
        runtime/animation/scene/SceneAnimationAssets.cpp
        runtime/animation/scene/SceneAnimationState.cpp
        runtime/animation/scene/SceneAnimationParticipants.cpp
        runtime/animation/scene/SceneAnimationFixed.cpp
        runtime/animation/scene/SceneAnimationRootMotion.cpp
        runtime/animation/scene/SceneAnimationRuntime.cpp)
add_library(HoroEngine::AnimationSceneIntegration ALIAS HoroAnimationSceneIntegration)
target_compile_features(HoroAnimationSceneIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationSceneIntegration
        PUBLIC HoroEngine::RuntimeScene HoroEngine::AnimationRuntime HoroEngine::Foundation
        PRIVATE HoroEngine::AnimationCookedAssets HoroAnimationGraphCommitInternal
                HoroAnimationClipProgramInternal HoroAnimationClipPayloadBindingInternal)

add_library(HoroGameplayAnimationApi INTERFACE)
add_library(HoroEngine::GameplayAnimationApi ALIAS HoroGameplayAnimationApi)
target_link_libraries(HoroGameplayAnimationApi INTERFACE HoroEngine::GameplayApi HoroEngine::AnimationApi)
target_link_libraries(HoroGameplayRuntime PRIVATE HoroEngine::GameplayAnimationApi)
target_link_libraries(HoroGameplayModuleHost PRIVATE HoroEngine::GameplayAnimationApi)
target_link_libraries(HoroGameplayLua PRIVATE HoroEngine::GameplayAnimationApi)

add_library(HoroGameplayAnimationScene STATIC gameplay/GameplayAnimationScene.cpp)
add_library(HoroEngine::GameplayAnimationScene ALIAS HoroGameplayAnimationScene)
target_compile_features(HoroGameplayAnimationScene PRIVATE cxx_std_20)
target_link_libraries(HoroGameplayAnimationScene PUBLIC HoroEngine::GameplayAnimationApi HoroEngine::AnimationSceneIntegration)

include(runtime/pcg/CoreTargets.cmake)
include(runtime/pcg/SceneAdapterTargets.cmake)

add_library(HoroPCGTerrainAdapter STATIC
        runtime/pcg/terrain/TerrainInputSnapshot.cpp
)
add_library(HoroEngine::PCGTerrainAdapter ALIAS HoroPCGTerrainAdapter)
target_compile_features(HoroPCGTerrainAdapter PUBLIC cxx_std_20)
target_link_libraries(HoroPCGTerrainAdapter PUBLIC HoroEngine::PCG HoroEngine::TerrainApi)

include(runtime/vfx/simulation/Targets.cmake)

add_library(HoroVfxSceneContracts STATIC
        runtime/vfx/api/VfxErrors.cpp
        runtime/vfx/api/VfxIdentity.cpp)
add_library(HoroEngine::VfxSceneContracts ALIAS HoroVfxSceneContracts)
target_compile_features(HoroVfxSceneContracts PUBLIC cxx_std_20)
target_link_libraries(HoroVfxSceneContracts PUBLIC HoroEngine::Foundation HoroEngine::VfxFrameContracts)

add_library(HoroVfxApi STATIC
        runtime/vfx/api/CpuParticleBuffer.cpp
        runtime/vfx/api/CpuParticleSimulator.cpp
        runtime/vfx/api/CpuParticleSimulatorPreparation.cpp
        runtime/vfx/api/CpuParticleSimulatorReset.cpp
        runtime/vfx/api/CpuParticleSimulatorStages.cpp
        runtime/vfx/api/GpuParticleSimulator.cpp
        runtime/vfx/api/GpuParticleSimulatorPreparation.cpp
        runtime/vfx/api/VfxWorldGpu.cpp
        runtime/vfx/api/GpuParticleSimulatorInternal.h
        runtime/vfx/api/CpuParticleSpawnPipeline.cpp
        runtime/vfx/api/EffectInstancePool.cpp
        runtime/vfx/api/ParticleSystemDescriptor.cpp
        runtime/vfx/api/VfxQualityPolicy.cpp
        runtime/vfx/api/VfxSpawnRequest.cpp
        runtime/vfx/api/VfxWorldSpawn.cpp
        runtime/vfx/api/VfxWorldSpawnAdmission.cpp
        runtime/vfx/api/VfxWorldSpawnExtraction.cpp
        runtime/vfx/api/VfxWorldSpawnPreparation.cpp
        runtime/vfx/api/VfxWorldSpawnUpdate.cpp
        runtime/vfx/api/VfxWorld.cpp
)
add_library(HoroEngine::VfxApi ALIAS HoroVfxApi)
target_compile_features(HoroVfxApi PUBLIC cxx_std_20)
target_link_libraries(HoroVfxApi
        PUBLIC HoroEngine::Foundation HoroEngine::AssetIdentity HoroEngine::RenderMaterialData
                HoroEngine::VfxRenderData HoroEngine::VfxSimulationData HoroEngine::VfxSceneContracts
        PRIVATE nlohmann_json::nlohmann_json
)

add_library(HoroGameplayVfxIntegration STATIC
        gameplay/vfx/GameplayVfxErrors.cpp
        gameplay/vfx/GameplayVfxBindingTable.cpp
        gameplay/vfx/GameplayVfxBindingCompile.cpp
        gameplay/vfx/GameplayVfxBindingValidation.cpp
        gameplay/vfx/GameplayVfxBindingDecode.cpp
        gameplay/vfx/GameplayVfxBindingEncode.cpp
        gameplay/vfx/GameplayVfxContext.cpp
        gameplay/vfx/GameplayVfxHostAccess.cpp
        gameplay/vfx/GameplayVfxSourceCommit.cpp
        gameplay/vfx/GameplayVfxSourceSeal.cpp)
add_library(HoroEngine::GameplayVfxIntegration ALIAS HoroGameplayVfxIntegration)
target_compile_features(HoroGameplayVfxIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayVfxIntegration
        PUBLIC HoroEngine::GameplayApi HoroEngine::VfxApi HoroEngine::AssetRuntime HoroEngine::RenderSceneData
        PRIVATE nlohmann_json::nlohmann_json)

# Trusted host controls stay outside the optional gameplay SDK client surface.
set(HORO_GAMEPLAY_VFX_HOST_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/gameplay_vfx_host_headers")
file(MAKE_DIRECTORY "${HORO_GAMEPLAY_VFX_HOST_HEADERS}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/gameplay/vfx/GameplayVfxHostAccess.h"
    "${HORO_GAMEPLAY_VFX_HOST_HEADERS}/GameplayVfxHostAccess.h")
add_library(HoroGameplayVfxHostInternal INTERFACE)
target_include_directories(HoroGameplayVfxHostInternal INTERFACE "${HORO_GAMEPLAY_VFX_HOST_HEADERS}")
target_link_libraries(HoroGameplayVfxHostInternal INTERFACE HoroEngine::GameplayVfxIntegration)

add_library(HoroGameplayVfxSceneIntegration STATIC gameplay/vfx/GameplayVfxScene.cpp)
add_library(HoroEngine::GameplayVfxSceneIntegration ALIAS HoroGameplayVfxSceneIntegration)
target_compile_features(HoroGameplayVfxSceneIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayVfxSceneIntegration
        PUBLIC HoroEngine::GameplayVfxIntegration HoroEngine::RuntimeScene HoroEngine::Runtime
        PRIVATE HoroGameplayVfxHostInternal)

target_link_libraries(HoroGameplayRuntime PRIVATE HoroEngine::GameplayVfxIntegration HoroGameplayVfxHostInternal)
target_link_libraries(HoroGameplayLua PRIVATE HoroEngine::GameplayVfxIntegration HoroGameplayVfxHostInternal)

add_library(HoroDestructionApi STATIC
        runtime/destruction/api/DestructionCanonicalState.cpp
        runtime/destruction/api/DestructionCommand.cpp
        runtime/destruction/api/DestructionComposition.cpp
        runtime/destruction/api/DestructionErrors.cpp
        runtime/destruction/api/DestructionIdentity.cpp
        runtime/destruction/api/DestructionRegistry.cpp
        runtime/destruction/api/DestructionStateMachine.cpp
        runtime/destruction/api/DestructibleDescriptor.cpp
)
add_library(HoroEngine::DestructionApi ALIAS HoroDestructionApi)
target_compile_features(HoroDestructionApi PUBLIC cxx_std_20)
target_link_libraries(HoroDestructionApi PUBLIC HoroEngine::Foundation HoroEngine::AssetIdentity)

add_library(HoroDestructionCook STATIC
        runtime/destruction/cook/StructuralGraphCook.cpp
        runtime/destruction/cook/ChunkMeshCook.cpp
        runtime/destruction/cook/ChunkMeshVoronoi.cpp
        runtime/destruction/cook/ChunkMeshImport.cpp
        runtime/destruction/cook/OfflineVoronoi.cpp
        runtime/destruction/cook/OfflineVoronoiChunks.cpp
        runtime/destruction/cook/OfflineVoronoiClipping.cpp
        runtime/destruction/cook/OfflineVoronoiProvenance.cpp
        runtime/destruction/cook/OfflineVoronoiValidation.cpp
        runtime/destruction/cook/PreFracturedIntersection.cpp
        runtime/destruction/cook/PreFracturedImport.cpp
)
add_library(HoroEngine::DestructionCook ALIAS HoroDestructionCook)
target_compile_features(HoroDestructionCook PUBLIC cxx_std_20)
target_link_libraries(HoroDestructionCook PUBLIC HoroEngine::DestructionApi HoroEngine::BuiltinMeshImporters)
# Packaged artifact codec contains no source geometry or offline cook implementation.
add_library(HoroDestructionCollisionArtifacts STATIC runtime/destruction/cook/ChunkCollisionArtifact.cpp)
add_library(HoroEngine::DestructionCollisionArtifacts ALIAS HoroDestructionCollisionArtifacts)
target_compile_features(HoroDestructionCollisionArtifacts PUBLIC cxx_std_20)
target_link_libraries(HoroDestructionCollisionArtifacts PUBLIC HoroEngine::DestructionApi HoroEngine::PhysicsCollision)

# Offline adapter; runtime/API targets retain no Physics cooker dependency.
add_library(HoroDestructionPhysicsCook STATIC runtime/destruction/cook/ChunkCollisionCook.cpp)
add_library(HoroEngine::DestructionPhysicsCook ALIAS HoroDestructionPhysicsCook)
target_compile_features(HoroDestructionPhysicsCook PUBLIC cxx_std_20)
target_link_libraries(HoroDestructionPhysicsCook PUBLIC HoroEngine::DestructionCook HoroEngine::DestructionCollisionArtifacts)

add_library(HoroDestructionRuntime STATIC
        runtime/destruction/runtime/DestructionDamageRuntime.cpp
        runtime/destruction/runtime/DestructionEventStream.cpp
)
add_library(HoroEngine::DestructionRuntime ALIAS HoroDestructionRuntime)
target_compile_features(HoroDestructionRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroDestructionRuntime PUBLIC HoroEngine::DestructionApi)

add_library(HoroDestructionSaveIntegration STATIC
        runtime/destruction/save/DestructionRestore.cpp
        runtime/destruction/save/DestructionSaveCapture.cpp
        runtime/destruction/save/DestructionSaveCodec.cpp
        runtime/destruction/save/DestructionSaveAdapter.cpp)
add_library(HoroEngine::DestructionSaveIntegration ALIAS HoroDestructionSaveIntegration)
target_compile_features(HoroDestructionSaveIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroDestructionSaveIntegration PUBLIC HoroEngine::DestructionRuntime HoroEngine::Runtime)

add_library(HoroDestructionApplication STATIC application/destruction/DestructionEventDispatcher.cpp
        application/destruction/DestructionScenePublication.cpp
        application/destruction/DestructionSceneRestore.cpp)
add_library(HoroEngine::DestructionApplication ALIAS HoroDestructionApplication)
target_compile_features(HoroDestructionApplication PUBLIC cxx_std_20)
target_link_libraries(HoroDestructionApplication PUBLIC HoroEngine::DestructionRuntime HoroEngine::DestructionSaveIntegration
        HoroEngine::RuntimeSceneCore HoroEngine::WorldPartitionModel)

add_library(HoroDestructionSceneIntegration STATIC application/destruction/DestructionCell.cpp)
add_library(HoroEngine::DestructionSceneIntegration ALIAS HoroDestructionSceneIntegration)
target_compile_features(HoroDestructionSceneIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroDestructionSceneIntegration PUBLIC HoroEngine::DestructionApplication
        HoroEngine::Physics HoroEngine::RenderFrontend HoroEngine::WorldStreaming)

add_library(HoroDestructionReplication STATIC
        runtime/destruction/network/DestructionReplicationDescriptor.cpp
        runtime/destruction/network/DestructionReplicationEncoding.cpp
)
add_library(HoroEngine::DestructionReplication ALIAS HoroDestructionReplication)
target_compile_features(HoroDestructionReplication PUBLIC cxx_std_20)
target_link_libraries(HoroDestructionReplication PUBLIC HoroEngine::DestructionApi HoroEngine::NetworkApi)

add_library(HoroFractureDocument STATIC
        editor/fracture/FractureAssetDocument.cpp
        editor/fracture/FractureDocumentErrors.cpp
        editor/fracture/FractureSourceCodec.cpp
        editor/fracture/FractureSourceValidation.cpp
)
add_library(HoroEngine::FractureDocument ALIAS HoroFractureDocument)
target_compile_features(HoroFractureDocument PUBLIC cxx_std_20)
target_link_libraries(HoroFractureDocument PUBLIC HoroEngine::DestructionApi)

add_library(HoroCinematicModel STATIC
        runtime/cinematic/model/EventTrack.cpp
        runtime/cinematic/model/EventTrackErrors.cpp
        runtime/cinematic/model/PropertyTrack.cpp
        runtime/cinematic/model/TransformTrack.cpp
        runtime/cinematic/model/SequenceScene.cpp
)
add_library(HoroEngine::CinematicModel ALIAS HoroCinematicModel)
target_compile_features(HoroCinematicModel PUBLIC cxx_std_20)
target_link_libraries(HoroCinematicModel
        PUBLIC HoroEngine::Foundation HoroEngine::SceneIdentity HoroEngine::CinematicSequenceAsset
)

add_library(HoroCinematicRuntime STATIC
        runtime/cinematic/player/EventDispatcher.cpp
        runtime/cinematic/player/EventSession.cpp
        runtime/cinematic/player/PropertyTrackRuntime.cpp
        runtime/cinematic/player/SequenceEvaluation.cpp
        runtime/cinematic/player/SequenceFrameCameraValidation.h
        runtime/cinematic/player/SequenceFrameBlend.cpp
        runtime/cinematic/player/SequenceEvaluationErrors.cpp
        runtime/cinematic/player/SequencePlayer.cpp
        runtime/cinematic/player/SequencePlayerErrors.cpp
        runtime/cinematic/player/SequencePlaybackRuntime.cpp
        runtime/cinematic/player/SequencePlaybackRuntimeErrors.cpp
        runtime/cinematic/player/SequencePlaybackRuntimeService.cpp
)
add_library(HoroEngine::CinematicRuntime ALIAS HoroCinematicRuntime)
target_compile_features(HoroCinematicRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroCinematicRuntime PUBLIC HoroEngine::CinematicModel)

add_library(HoroCinematicPackage STATIC runtime/cinematic/package/SequencePackage.cpp)
add_library(HoroEngine::CinematicPackage ALIAS HoroCinematicPackage)
target_compile_features(HoroCinematicPackage PUBLIC cxx_std_20)
target_link_libraries(HoroCinematicPackage PUBLIC HoroEngine::CinematicSequenceAsset HoroEngine::AssetRuntime)

add_library(HoroCinematicMediaBridge STATIC runtime/cinematic/media/SequenceMedia.cpp)
add_library(HoroEngine::CinematicMediaBridge ALIAS HoroCinematicMediaBridge)
target_compile_features(HoroCinematicMediaBridge PUBLIC cxx_std_20)
target_link_libraries(HoroCinematicMediaBridge
        PUBLIC HoroEngine::CinematicSequenceAsset HoroEngine::AnimationRuntime HoroEngine::AudioFrontend)

add_library(HoroCinematicVfxBridge STATIC
        runtime/cinematic/vfx/CinematicVfxEventAdapter.cpp
        runtime/cinematic/vfx/CinematicVfxPayloadPreparation.cpp)
add_library(HoroEngine::CinematicVfxBridge ALIAS HoroCinematicVfxBridge)
target_compile_features(HoroCinematicVfxBridge PUBLIC cxx_std_20)
target_link_libraries(HoroCinematicVfxBridge
        PUBLIC HoroEngine::CinematicRuntime HoroEngine::GameplayVfxIntegration
        PRIVATE HoroEngine::Extensions)

add_library(HoroCameraRuntime STATIC
        runtime/camera/CameraErrors.cpp
        runtime/camera/CameraService.cpp
        runtime/camera/SceneCamera.cpp
)
add_library(HoroEngine::CameraRuntime ALIAS HoroCameraRuntime)
target_compile_features(HoroCameraRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroCameraRuntime PUBLIC HoroEngine::RuntimeSceneCore HoroEngine::RenderSceneData)

add_library(HoroCinematicCameraRuntime STATIC runtime/cinematic/camera/CameraCutRuntime.cpp)
add_library(HoroEngine::CinematicCameraRuntime ALIAS HoroCinematicCameraRuntime)
target_compile_features(HoroCinematicCameraRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroCinematicCameraRuntime PUBLIC HoroEngine::CinematicRuntime HoroEngine::CameraRuntime)

include(runtime/navigation/RuntimeTargets.cmake)

add_library(HoroNavigationCharacterIntegration STATIC
        runtime/navigation/integration/NavigationCharacterAdapter.cpp
)
add_library(HoroEngine::NavigationCharacterIntegration ALIAS HoroNavigationCharacterIntegration)
target_compile_features(HoroNavigationCharacterIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationCharacterIntegration PUBLIC HoroEngine::NavigationRuntime HoroEngine::CharacterInput)

add_library(HoroNavigationSceneIntegration STATIC
        runtime/navigation/integration/NavigationSceneActivation.cpp
        runtime/navigation/integration/NavigationSceneAgentLifecycle.cpp
        runtime/navigation/integration/NavigationSceneLinkCapture.cpp
)
add_library(HoroEngine::NavigationSceneIntegration ALIAS HoroNavigationSceneIntegration)
target_compile_features(HoroNavigationSceneIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationSceneIntegration PUBLIC HoroEngine::NavigationRuntime HoroEngine::RuntimeSceneCore)

add_library(HoroProjectAssetRegistrySource STATIC application/assets/ProjectAssetRegistrySource.cpp)
add_library(HoroEngine::ProjectAssetRegistrySource ALIAS HoroProjectAssetRegistrySource)
target_compile_features(HoroProjectAssetRegistrySource PUBLIC cxx_std_20)
target_link_libraries(HoroProjectAssetRegistrySource PUBLIC HoroEngine::AssetCatalog HoroEngine::ProjectReadFilesApi)

include(application/navigation/BakeContractsTargets.cmake)

add_library(HoroNavigationBakeService STATIC
        application/navigation/NavigationBakeService.cpp
        application/navigation/NavigationBakeCook.cpp
        application/navigation/NavigationBakeSourceAuthority.cpp
        application/navigation/NavigationBakePublication.cpp
        application/navigation/NavigationBakeDiagnostics.cpp
        application/navigation/NavigationBakeDiagnosticCodec.cpp
        application/navigation/NavigationBakeDiagnosticProjection.cpp
)
add_library(HoroEngine::NavigationBakeService ALIAS HoroNavigationBakeService)
target_compile_features(HoroNavigationBakeService PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationBakeService PUBLIC HoroEngine::NavigationApi HoroEngine::NavigationBakeContracts HoroEngine::NavigationBakeJobs
        HoroEngine::AssetCore HoroEngine::SceneIdentity
        PRIVATE nlohmann_json::nlohmann_json)

include(application/navigation/BakeSourceModelTargets.cmake)

add_library(HoroNavigationBakeAutomation STATIC
        application/navigation/NavigationBakeApplication.cpp
        application/navigation/NavigationProjectBakeInput.cpp
        application/navigation/NavigationProjectBakeTileLayout.cpp
        application/navigation/NavigationProjectBakeSource.cpp
        application/navigation/NavigationPrimitiveGeometry.cpp
        application/navigation/NavigationSceneBakeGeometry.cpp
        application/navigation/NavigationSceneBakeGraph.cpp
        application/navigation/NavigationGeometryClip.cpp
        application/navigation/NavigationSceneBakeRegions.cpp
        application/navigation/NavigationRegionClip.cpp
        application/navigation/NavigationRegionGeometry.cpp
)
add_library(HoroEngine::NavigationBakeAutomation ALIAS HoroNavigationBakeAutomation)
target_compile_features(HoroNavigationBakeAutomation PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationBakeAutomation
        PUBLIC HoroEngine::NavigationProjectSettings HoroEngine::ProjectCompatibility HoroEngine::SceneSource
        HoroEngine::ProjectReadFilesApi HoroEngine::NavigationApi HoroEngine::PhysicsAuthoring
        HoroEngine::NavigationBakeService HoroEngine::NavigationBakeSourceModel HoroEngine::NavigationBakeContracts
        PRIVATE HoroEngine::AssetCatalog HoroEngine::ProjectAssetRegistrySource)

include(cmake/XRRuntimeTargets.cmake)

add_library(HoroXRApi STATIC
        runtime/xr/api/XRLightProjection.cpp
        runtime/xr/api/XRMultiviewScene.cpp
)
add_library(HoroEngine::XRApi ALIAS HoroXRApi)
target_compile_features(HoroXRApi PUBLIC cxx_std_20)
target_link_libraries(HoroXRApi PUBLIC HoroEngine::XRCoreApi HoroEngine::XRViewPlan HoroEngine::RenderApi)

add_library(HoroNavigationCellContent STATIC
        runtime/navigation/integration/NavigationCellTileSelection.cpp
)
add_library(HoroEngine::NavigationCellContent ALIAS HoroNavigationCellContent)
target_compile_features(HoroNavigationCellContent PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationCellContent PUBLIC HoroEngine::NavigationApi HoroEngine::AssetIdentity)

add_library(HoroNavigationAssetSceneIntegration STATIC
        runtime/navigation/integration/NavMeshAssetLoading.cpp
        runtime/navigation/integration/NavigationAssetSceneActivation.cpp
)
add_library(HoroEngine::NavigationAssetSceneIntegration ALIAS HoroNavigationAssetSceneIntegration)
target_compile_features(HoroNavigationAssetSceneIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationAssetSceneIntegration PUBLIC HoroEngine::NavigationSceneIntegration HoroEngine::AssetRuntime)

add_library(HoroNavigationContentAdmission STATIC
        application/navigation/NavigationContentAdmission.cpp
        application/navigation/NavigationContentSmoke.cpp
)
add_library(HoroEngine::NavigationContentAdmission ALIAS HoroNavigationContentAdmission)
target_compile_features(HoroNavigationContentAdmission PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationContentAdmission
        PUBLIC HoroEngine::ReleaseVerification HoroEngine::NavigationAssetSceneIntegration
        PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroNavigationContentIntegration STATIC application/navigation/NavigationContentIntegration.cpp)
add_library(HoroEngine::NavigationContentIntegration ALIAS HoroNavigationContentIntegration)
target_compile_features(HoroNavigationContentIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationContentIntegration PUBLIC HoroEngine::NavigationContentAdmission
        PRIVATE HoroEngine::AssetCore nlohmann_json::nlohmann_json)

add_library(HoroXRAnchorSaveIntegration STATIC runtime/xr/runtime/XRAnchorPersistence.cpp)
add_library(HoroEngine::XRAnchorSaveIntegration ALIAS HoroXRAnchorSaveIntegration)
target_compile_features(HoroXRAnchorSaveIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroXRAnchorSaveIntegration PUBLIC HoroEngine::XRRuntime HoroEngine::Runtime)

include(runtime/xr/input/Targets.cmake)

add_library(HoroXRCharacterLocomotion STATIC
    runtime/xr/locomotion/XRCharacterLocomotion.cpp
    runtime/xr/locomotion/XRLocomotionPolicy.cpp
)
add_library(HoroEngine::XRCharacterLocomotion ALIAS HoroXRCharacterLocomotion)
target_compile_features(HoroXRCharacterLocomotion PUBLIC cxx_std_20)
target_link_libraries(HoroXRCharacterLocomotion PUBLIC HoroEngine::XRCoreApi HoroEngine::Input HoroEngine::Physics HoroEngine::Runtime)

include(runtime/xr/simulator/Targets.cmake)

if(HORO_BUILD_XR_OPENXR)
    include(runtime/xr/openxr/Targets.cmake)

    add_library(HoroXROpenXRAnchorSaveHost STATIC runtime/xr/openxr/OpenXRProtectedAnchorStore.cpp)
    target_link_libraries(HoroXROpenXRAnchorSaveHost PUBLIC HoroXROpenXRHostInterface HoroEngine::XRAnchorSaveIntegration
        PRIVATE HoroXROpenXR)
    target_compile_features(HoroXROpenXRAnchorSaveHost PRIVATE cxx_std_20)
endif()

add_library(HoroVirtualTextureImport STATIC
        runtime/virtual_texture/SourceImport.cpp
        runtime/virtual_texture/TextureReference.cpp
)
add_library(HoroEngine::VirtualTextureImport ALIAS HoroVirtualTextureImport)
target_compile_features(HoroVirtualTextureImport PUBLIC cxx_std_20)
target_link_libraries(HoroVirtualTextureImport PUBLIC HoroEngine::Foundation HoroEngine::AssetIdentity)

add_library(HoroVirtualTextureCook STATIC
        runtime/virtual_texture/MipFilter.cpp
        runtime/virtual_texture/PageEncoding.cpp
        runtime/virtual_texture/PageExtraction.cpp
)
add_library(HoroEngine::VirtualTextureCook ALIAS HoroVirtualTextureCook)
target_compile_features(HoroVirtualTextureCook PUBLIC cxx_std_20)
target_link_libraries(HoroVirtualTextureCook PUBLIC HoroEngine::VirtualTextureImport PRIVATE miniz)

add_library(HoroVirtualTextureArtifacts STATIC
        runtime/virtual_texture/PageManifest.cpp
        runtime/virtual_texture/PageStore.cpp
        runtime/virtual_texture/TextureCookInput.cpp
)
add_library(HoroEngine::VirtualTextureArtifacts ALIAS HoroVirtualTextureArtifacts)
target_compile_features(HoroVirtualTextureArtifacts PUBLIC cxx_std_20)
target_link_libraries(HoroVirtualTextureArtifacts PUBLIC HoroEngine::VirtualTextureCook HoroEngine::AssetCookCache)

add_library(HoroVirtualTexturePublication STATIC
        application/virtual_texture/VirtualTexturePublication.cpp
        application/virtual_texture/VirtualTextureArchive.cpp
)
add_library(HoroEngine::VirtualTexturePublication ALIAS HoroVirtualTexturePublication)
target_compile_features(HoroVirtualTexturePublication PUBLIC cxx_std_20)
target_link_libraries(HoroVirtualTexturePublication PUBLIC HoroEngine::VirtualTextureArtifacts HoroEngine::AssetCore)

add_library(HoroVirtualTextureProvider STATIC
    runtime/virtual_texture/PageProvider.cpp
    runtime/virtual_texture/PageProviderSlot.cpp
    runtime/virtual_texture/PageOpen.cpp
)
add_library(HoroEngine::VirtualTextureProvider ALIAS HoroVirtualTextureProvider)
target_compile_features(HoroVirtualTextureProvider PUBLIC cxx_std_20)
target_link_libraries(HoroVirtualTextureProvider PUBLIC HoroEngine::VirtualTextureArtifacts HoroEngine::AssetRuntime)

add_library(HoroVirtualTextureDemand STATIC
        runtime/virtual_texture/PageDemand.cpp
        runtime/virtual_texture/PageHints.cpp
        runtime/virtual_texture/PagePriority.cpp
        runtime/virtual_texture/PageFeedback.cpp
        runtime/virtual_texture/PageReadAdmission.cpp
        runtime/virtual_texture/PageReadGroup.cpp
)
add_library(HoroEngine::VirtualTextureDemand ALIAS HoroVirtualTextureDemand)
target_compile_features(HoroVirtualTextureDemand PUBLIC cxx_std_20)
target_link_libraries(HoroVirtualTextureDemand PUBLIC HoroEngine::VirtualTextureProvider)

include(runtime/terrain/SourceTargets.cmake)
include(runtime/terrain/AuthoringTargets.cmake)

include(runtime/terrain/CookTargets.cmake)

add_library(HoroTerrainVirtualTexture STATIC runtime/terrain/virtual_texture/LayerCookInput.cpp)
add_library(HoroEngine::TerrainVirtualTexture ALIAS HoroTerrainVirtualTexture)
target_compile_features(HoroTerrainVirtualTexture PUBLIC cxx_std_20)
target_link_libraries(HoroTerrainVirtualTexture PUBLIC HoroEngine::TerrainImport HoroEngine::VirtualTextureArtifacts)

# Explicit application bridge: source capture/native publication stays outside portable Terrain producers.
add_library(HoroTerrainAuthoringApplication STATIC
        application/terrain/TerrainAuthoringCook.cpp
        application/terrain/TerrainAuthoringCookCapture.cpp
        application/terrain/TerrainAuthoringCookBundle.cpp
        application/terrain/TerrainAuthoredFoliageGrid.cpp
        application/terrain/TerrainAuthoredFoliageCook.cpp
        application/terrain/TerrainAuthoringCookStrategy.cpp
        application/terrain/TerrainAuthoringCookOperation.cpp
        application/terrain/TerrainAuthoringAssets.cpp)
add_library(HoroEngine::TerrainAuthoringApplication ALIAS HoroTerrainAuthoringApplication)
target_compile_features(HoroTerrainAuthoringApplication PUBLIC cxx_std_20)
target_link_libraries(HoroTerrainAuthoringApplication PUBLIC HoroEngine::AssetCore HoroEngine::TerrainImport
        HoroEngine::TerrainCook HoroEngine::TerrainAuthoring HoroEngine::ProjectMutationGuard HoroEngine::ProjectAssetImportApplication)

add_library(HoroTerrainProducerIntegration STATIC
        runtime/terrain/integration/TerrainProducerSnapshot.cpp
        runtime/terrain/integration/TerrainProducerSnapshotValidation.cpp
        runtime/terrain/integration/TerrainProducerSnapshotGeometry.cpp
        runtime/terrain/integration/TerrainProducerSnapshotFoliage.cpp
        runtime/terrain/integration/TerrainProducerSnapshotOwner.cpp
)
add_library(HoroEngine::TerrainProducerIntegration ALIAS HoroTerrainProducerIntegration)
target_compile_features(HoroTerrainProducerIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroTerrainProducerIntegration PUBLIC HoroEngine::TerrainCook HoroEngine::WorldStreaming)
add_library(HoroTerrainRender STATIC
        runtime/terrain/render/TerrainMaterialBinding.cpp
)
add_library(HoroEngine::TerrainRender ALIAS HoroTerrainRender)
target_compile_features(HoroTerrainRender PUBLIC cxx_std_20)
target_link_libraries(HoroTerrainRender PUBLIC HoroEngine::TerrainApi HoroEngine::RenderApi)

add_library(HoroTerrainRuntime STATIC
        runtime/terrain/runtime/TerrainAsyncJobs.cpp
)
add_library(HoroTerrainStreaming STATIC runtime/terrain/streaming/TerrainResidencyCache.cpp)
add_library(HoroEngine::TerrainStreaming ALIAS HoroTerrainStreaming)
target_compile_features(HoroTerrainStreaming PUBLIC cxx_std_20)
target_link_libraries(HoroTerrainStreaming PUBLIC HoroEngine::TerrainApi HoroEngine::WorldStreaming)

add_library(HoroEngine::TerrainRuntime ALIAS HoroTerrainRuntime)
target_compile_features(HoroTerrainRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroTerrainRuntime PUBLIC HoroEngine::TerrainApi HoroEngine::Foundation)

include(runtime/navigation/PortableProviderTargets.cmake)
include(runtime/navigation/RecastProviderTargets.cmake)

include(runtime/world_streaming/PartitionModelTargets.cmake)

add_library(HoroWorldStreaming STATIC
        runtime/world_streaming/StreamingCellEncoding.cpp
        runtime/world_streaming/StreamingCellInspection.cpp
        runtime/world_streaming/WorldIndexEncoding.cpp
        runtime/world_streaming/WorldIndexDecoding.cpp
        runtime/world_streaming/WorldDependencyArtifactEncoding.cpp
        runtime/world_streaming/WorldDependencyArtifactDecoding.cpp
        runtime/world_streaming/WorldDependencyArtifactModel.cpp
        runtime/world_streaming/WorldArtifactErrors.cpp
        runtime/world_streaming/CellAttachmentManifest.cpp
        runtime/world_streaming/CellAttachmentErrors.cpp
        runtime/world_streaming/NetworkStreamingAuthority.cpp
        runtime/world_streaming/OriginFrame.cpp
        runtime/world_streaming/OriginRebaseTransaction.cpp
        runtime/world_streaming/OriginShiftPolicy.cpp
        runtime/world_streaming/RuntimeEntityCellExitOperation.cpp
        runtime/world_streaming/WorldEntityReferenceFixup.cpp
        runtime/world_streaming/CookedWorldIndexManifest.cpp
        runtime/world_streaming/FallbackStreamingProvider.cpp
        runtime/world_streaming/StreamingBudgetModel.cpp
        runtime/world_streaming/StreamingFeatureBudgetPolicy.cpp
        runtime/world_streaming/StreamingFeatureBudgetReservations.cpp
        runtime/world_streaming/SharedAssetResidency.cpp
        runtime/world_streaming/StreamingCellOperation.cpp
        runtime/world_streaming/StreamingCellCandidate.cpp
        runtime/world_streaming/StreamingCellArtifact.cpp
        runtime/world_streaming/StreamingCellAssetRequest.cpp
        runtime/world_streaming/WorldPackageChunkAssignment.cpp
        runtime/world_streaming/StreamingOwnerFrameBudget.cpp
        runtime/world_streaming/StreamingCellActivation.cpp
        runtime/world_streaming/StreamingCellDirection.cpp
        runtime/world_streaming/StreamingCellStability.cpp
        runtime/world_streaming/StreamingFailurePolicy.cpp
        runtime/world_streaming/StreamingCellState.cpp
        runtime/world_streaming/StreamingSchedulerAdmission.cpp
        runtime/world_streaming/WorldDependencyPlan.cpp
        runtime/world_streaming/StreamingDesiredStateReduction.cpp
        runtime/world_streaming/StreamingPriorityPolicy.cpp
        runtime/world_streaming/StreamingEvictionPolicy.cpp
        runtime/world_streaming/StreamingFairQueue.cpp
        runtime/world_streaming/StreamingSourcePlanner.cpp
        runtime/world_streaming/StreamingSourceRegistration.cpp
        runtime/world_streaming/StreamingSourcePlannerGeometry.cpp
        runtime/world_streaming/StreamingTravelReadiness.cpp
        runtime/world_streaming/StreamingSourcePrefetch.cpp
        runtime/world_streaming/WorldLayerFiltering.cpp
        runtime/world_streaming/WorldLayerOwnershipModel.cpp
        runtime/world_streaming/WorldLayerIdentity.cpp
        runtime/world_streaming/WorldLayerState.cpp
        runtime/world_streaming/WorldObjectOwnership.cpp
        runtime/world_streaming/WorldPartitionCapabilityProfile.cpp
        runtime/world_streaming/WorldPartitionRegistry.cpp
        runtime/world_streaming/WorldStreamingRuntimeComposition.cpp
        runtime/world_streaming/WorldStreamingDiagnosticSnapshot.cpp
        runtime/world_streaming/WorldStreamingMetrics.cpp
        runtime/world_streaming/WorldStreamingTrace.cpp
)
add_library(HoroEngine::WorldStreaming ALIAS HoroWorldStreaming)
target_compile_features(HoroWorldStreaming PUBLIC cxx_std_20)
target_link_libraries(HoroWorldStreaming PUBLIC HoroEngine::WorldPartitionModel HoroEngine::Foundation HoroEngine::AssetRuntime
    PRIVATE utf8proc)

# Scene owns CoreEcs baseline semantics; this host-composed seam leaves streaming policy and ECS targets independent.
include(runtime/scene/CellSchemaTargets.cmake)
add_library(HoroSceneCellPayload STATIC
        runtime/scene/SceneCellPayloadCodec.cpp
        runtime/scene/RuntimeSceneCellAttachment.cpp
        runtime/scene/SceneCellAttachments.cpp
        runtime/scene/RuntimeSceneCellPayload.cpp
        runtime/scene/RuntimeSceneCellLayers.cpp
        runtime/scene/RuntimeSceneCellPayloadErrors.cpp
        runtime/scene/IncrementalSceneCellCook.cpp
        runtime/scene/WorldBuildValidation.cpp
)
add_library(HoroEngine::SceneCellPayload ALIAS HoroSceneCellPayload)
target_compile_features(HoroSceneCellPayload PUBLIC cxx_std_20)
target_link_libraries(HoroSceneCellPayload PUBLIC HoroEngine::RuntimeSceneService HoroEngine::WorldStreaming HoroEngine::SceneCellSchemas)

# Offline tooling composition above the three independent semantic, format and durable owners.
# This target is deliberately non-installed; applications explicitly supply source, release and I/O authority.
add_library(HoroWorldCookIntegration STATIC
        world_cook/WorldCookEncoding.cpp
        world_cook/WorldCookInventory.cpp
        world_cook/WorldCookValidation.cpp
        world_cook/WorldCookPublication.cpp)
add_library(HoroEngine::WorldCookIntegration ALIAS HoroWorldCookIntegration)
target_compile_features(HoroWorldCookIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroWorldCookIntegration PUBLIC HoroEngine::SceneCellPayload HoroEngine::WorldStreaming HoroEngine::AssetCore
    HoroEngine::NavigationCellContent)

# Explicit application bridge; generic Application/ProjectSettings never depend back on Prefab.
add_library(HoroPrefabProjectSettings STATIC application/project/PrefabProjectSettings.cpp)
add_library(HoroEngine::PrefabProjectSettings ALIAS HoroPrefabProjectSettings)
target_compile_features(HoroPrefabProjectSettings PUBLIC cxx_std_20)
target_link_libraries(HoroPrefabProjectSettings PUBLIC HoroEngine::Foundation HoroEngine::AssetSourcePublication HoroEngine::Prefab)

# Runtime-only integration: Scene remains independent from Prefab and source authoring.
add_library(HoroPrefabRuntime STATIC
        runtime/prefab/PrefabTemplateProvider.cpp
        runtime/prefab/PrefabTemplateLoading.cpp
        runtime/prefab/PrefabSpawnService.cpp
        runtime/prefab/PrefabSpawnState.h
)
add_library(HoroEngine::PrefabRuntime ALIAS HoroPrefabRuntime)
target_compile_features(HoroPrefabRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroPrefabRuntime PUBLIC HoroEngine::Prefab HoroEngine::RuntimeSceneService)

# Load/cook bridge. RuntimeScene never depends on prefab source authoring or Editor.
horo_add_prefab_runtime_persistence_targets()
target_sources(HoroPrefabRuntime PRIVATE
    runtime/prefab/PrefabRuntimeProjection.cpp
    runtime/prefab/PrefabPreparedGroup.cpp
    runtime/prefab/PrefabCookedOverrides.cpp
    runtime/prefab/PreparedPrefabSpawn.cpp
)

add_library(HoroAndroidInputIntegration STATIC platform/android/AndroidInput.cpp)
add_library(HoroEngine::AndroidInputIntegration ALIAS HoroAndroidInputIntegration)
target_compile_features(HoroAndroidInputIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroAndroidInputIntegration PUBLIC HoroEngine::Input)

# Host-facing bridge: Input remains independent of Runtime UI, and Runtime UI
# retains its Foundation/Assets-only contract.
add_library(HoroRuntimeUiInput STATIC
        runtime/ui/input/UiTextInputAdapter.cpp
        runtime/ui/input/UiNavigationInput.cpp
        runtime/ui/input/UiInputDebugger.cpp
        runtime/ui/input/UiPointerInput.cpp
)
add_library(HoroEngine::RuntimeUiInput ALIAS HoroRuntimeUiInput)
target_compile_features(HoroRuntimeUiInput PUBLIC cxx_std_20)
target_link_libraries(HoroRuntimeUiInput PUBLIC HoroEngine::Input HoroEngine::RuntimeUiCore)

include(runtime/renderer/api/Targets.cmake)
include(runtime/renderer/BackendContractTargets.cmake)
include(editor/renderer/ViewportSurfaceTargets.cmake)

add_library(HoroShaderCompilation STATIC
    runtime/renderer/api/ShaderCompilerPipeline.cpp
    runtime/renderer/api/ShaderCompilerArtifactKey.cpp)
add_library(HoroEngine::ShaderCompilation ALIAS HoroShaderCompilation)
target_compile_features(HoroShaderCompilation PUBLIC cxx_std_20)
target_link_libraries(HoroShaderCompilation PUBLIC HoroEngine::ShaderContracts)

# Portable normalization of actual tool evidence; runtime value/identity consumers remain in RenderApi.
add_library(HoroShaderReflectionCookInternal STATIC
    runtime/renderer/shader_cook/RegisterRasterReflectionProfile.cpp
    runtime/renderer/shader_cook/RegisterRasterReflectionNormalization.cpp
    runtime/renderer/shader_cook/RegisterRasterNativeEvidence.cpp
    runtime/renderer/shader_cook/RegisterRasterOpenGLEvidence.cpp
    runtime/renderer/shader_cook/RegisterRasterMetalEvidence.cpp
    runtime/renderer/shader_cook/RegisterRasterStorageProfile.cpp
    runtime/renderer/shader_cook/RegisterRasterMetalStorageEvidence.cpp
    runtime/renderer/shader_cook/RegisterRasterStorageNormalization.cpp
    runtime/renderer/shader_cook/LightCullingMetalReflectionProfile.cpp
    runtime/renderer/shader_cook/LightCullingMetalReflectionNative.cpp
    runtime/renderer/shader_cook/LightCullingMetalReflectionSpirv.cpp
    runtime/renderer/shader_cook/LightCullingMetalReflectionStorage.cpp
    runtime/renderer/shader_cook/LightCullingMetalReflectionNormalization.cpp
    runtime/renderer/shader_cook/ExposureGpuReflectionProfile.cpp
    runtime/renderer/shader_cook/ExposureGpuReflectionNative.cpp
    runtime/renderer/shader_cook/ExposureGpuReflectionNormalization.cpp
    runtime/renderer/shader_cook/ExposureGpuReflectionSpirv.cpp
    runtime/renderer/shader_cook/VfxGpuReflectionProfile.cpp
    runtime/renderer/shader_cook/VfxGpuReflectionSpirv.cpp
    runtime/renderer/shader_cook/VfxGpuReflectionNative.cpp
    runtime/renderer/shader_cook/VfxGpuReflectionNormalization.cpp
    runtime/renderer/shader_cook/VfxGpuVulkanReflectionProfile.cpp
    runtime/renderer/shader_cook/VfxGpuVulkanReflectionNormalization.cpp
    runtime/renderer/shader_cook/VulkanReflectionNormalization.cpp
    runtime/renderer/shader_cook/UiPaintMetalReflectionNormalization.cpp
    runtime/renderer/shader_cook/VfxMetalReflectionNormalization.cpp)
target_compile_features(HoroShaderReflectionCookInternal PUBLIC cxx_std_20)
target_include_directories(HoroShaderReflectionCookInternal PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/shader_cook/include>")
target_link_libraries(HoroShaderReflectionCookInternal PUBLIC HoroEngine::RenderApi PRIVATE HoroFoundationJsonInternal)

add_library(HoroEditorVulkanShaderInternal STATIC
    editor/renderer/vulkan/shader/EditorVulkanViewportShader.cpp)
target_compile_features(HoroEditorVulkanShaderInternal PUBLIC cxx_std_20)
target_include_directories(HoroEditorVulkanShaderInternal PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/vulkan/shader/include>")
target_link_libraries(HoroEditorVulkanShaderInternal PUBLIC HoroShaderReflectionCookInternal)

add_library(HoroShaderCompilerToolchain STATIC
        runtime/renderer/toolchain/ShaderCompilerToolchainCatalog.cpp
        runtime/renderer/toolchain/ShaderCompilerToolchain.cpp
        runtime/renderer/toolchain/ShaderCompilerRoute.cpp
        runtime/renderer/toolchain/ShaderReflectionRoute.cpp
        runtime/renderer/toolchain/ShaderCompilerToolchainSupport.cpp
)
add_library(HoroEngine::ShaderCompilerToolchain ALIAS HoroShaderCompilerToolchain)
target_compile_features(HoroShaderCompilerToolchain PUBLIC cxx_std_20)
target_include_directories(HoroShaderCompilerToolchain
        PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/toolchain>
)
target_link_libraries(HoroShaderCompilerToolchain
        PUBLIC HoroEngine::ShaderCompilation HoroShaderReflectionCookInternal
        PRIVATE HoroEngine::Platform
)

add_library(HoroShaderBuild STATIC application/render/ShaderBuildService.cpp)
add_library(HoroEngine::ShaderBuild ALIAS HoroShaderBuild)
target_compile_features(HoroShaderBuild PUBLIC cxx_std_20)
target_link_libraries(HoroShaderBuild PUBLIC HoroEngine::Foundation HoroEngine::ShaderCompilation)

add_library(HoroShaderHotReload STATIC
    application/render/ShaderHotReloadService.cpp
    application/render/ShaderHotReloadValidation.cpp
    application/render/ShaderHotReloadWorker.cpp
    application/render/ShaderHotReloadPublication.cpp)
add_library(HoroEngine::ShaderHotReload ALIAS HoroShaderHotReload)
target_compile_features(HoroShaderHotReload PUBLIC cxx_std_20)
target_link_libraries(HoroShaderHotReload PUBLIC HoroEngine::ShaderBuild)

# Backend-neutral, non-installed product color shader recipes shared by cook and native hosts.
add_library(HoroColorOutputShaderRecipeInternal STATIC
    runtime/renderer/color/ColorOutputShaderRecipe.cpp)
target_compile_features(HoroColorOutputShaderRecipeInternal PUBLIC cxx_std_20)
target_include_directories(HoroColorOutputShaderRecipeInternal PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/color/include")
target_link_libraries(HoroColorOutputShaderRecipeInternal PUBLIC HoroEngine::RenderApi)

# Read-only cooked product data has no compiler, process or editor dependency.
set(HORO_COLOR_OUTPUT_PACKAGE_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/color_output_package_headers")
file(MAKE_DIRECTORY "${HORO_COLOR_OUTPUT_PACKAGE_HEADERS}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/color/assets/include/ColorOutputPackage.h"
    "${HORO_COLOR_OUTPUT_PACKAGE_HEADERS}/ColorOutputPackage.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/color/assets/include/ColorCreativeLookPackage.h"
    "${HORO_COLOR_OUTPUT_PACKAGE_HEADERS}/ColorCreativeLookPackage.h")
add_library(HoroColorOutputPackageInternal STATIC
    runtime/renderer/color/assets/ColorOutputPackageCommon.cpp
    runtime/renderer/color/assets/ColorOutputAnalyticBundle.cpp
    runtime/renderer/color/assets/ColorOutputPackage.cpp
    runtime/renderer/color/assets/ColorCreativeLookPackage.cpp
    runtime/renderer/color/assets/ExposureGpuPackage.cpp)
target_compile_features(HoroColorOutputPackageInternal PUBLIC cxx_std_20)
target_include_directories(HoroColorOutputPackageInternal PUBLIC "${HORO_COLOR_OUTPUT_PACKAGE_HEADERS}")
target_link_libraries(HoroColorOutputPackageInternal
    PUBLIC HoroEngine::RenderApi
    PRIVATE HoroFoundationJsonInternal nlohmann_json::nlohmann_json HoroColorOutputShaderRecipeInternal)

add_library(HoroEditorViewportShaderRecipeInternal STATIC
    editor/renderer/shader/EditorViewportShaderRecipe.cpp
    editor/renderer/shader/EditorViewportClusteredShaderRecipe.cpp
    editor/renderer/shader/EditorViewportClusteredShaderParameters.cpp
    editor/renderer/shader/EditorViewportShaderParameters.cpp)
target_compile_features(HoroEditorViewportShaderRecipeInternal PUBLIC cxx_std_20)
target_include_directories(HoroEditorViewportShaderRecipeInternal PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/shader")
target_link_libraries(HoroEditorViewportShaderRecipeInternal PUBLIC HoroEngine::RenderApi)

include("${PROJECT_SOURCE_DIR}/cmake/HoroAndroidPresentationTargets.cmake")
horo_add_android_presentation_targets()

include(runtime/renderer/frontend/Targets.cmake)

# Host-only bridge: Terrain value extraction does not depend on renderer lifecycle.
add_library(HoroTerrainRenderIntegration STATIC
        runtime/terrain/render/TerrainRenderSnapshot.cpp
        runtime/terrain/render/TerrainTileResourceOwner.cpp
)
add_library(HoroEngine::TerrainRenderIntegration ALIAS HoroTerrainRenderIntegration)
target_compile_features(HoroTerrainRenderIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroTerrainRenderIntegration PUBLIC
        HoroEngine::TerrainCook HoroEngine::TerrainRender HoroEngine::RenderFrontend HoroEngine::WorldStreaming)

add_library(HoroSceneRenderExtraction STATIC runtime/renderer/frontend/LightSceneExtraction.cpp)
add_library(HoroEngine::SceneRenderExtraction ALIAS HoroSceneRenderExtraction)
target_compile_features(HoroSceneRenderExtraction PUBLIC cxx_std_20)
target_link_libraries(HoroSceneRenderExtraction PUBLIC HoroEngine::RuntimeSceneCore HoroEngine::RenderSceneData)

add_library(HoroWorldRenderOrigin STATIC runtime/renderer/frontend/RenderOriginScene.cpp)
add_library(HoroEngine::WorldRenderOrigin ALIAS HoroWorldRenderOrigin)
target_compile_features(HoroWorldRenderOrigin PUBLIC cxx_std_20)
target_link_libraries(HoroWorldRenderOrigin PUBLIC HoroEngine::RenderSceneData HoroEngine::WorldStreaming)

# Procedural geometry and caching consume the authored primitive contract.
include(runtime/scene/PrimitiveMeshTargets.cmake)

add_library(HoroSceneModel STATIC
        runtime/scene/PropertyBindingErrors.cpp
        runtime/scene/PropertyBindingRegistry.cpp
)
add_library(HoroEngine::SceneModel ALIAS HoroSceneModel)

target_compile_features(HoroSceneModel PUBLIC cxx_std_20)
target_include_directories(HoroSceneModel
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(HoroSceneModel
        PUBLIC HoroEngine::Foundation HoroEngine::GameplayAuthoringModel
)

# CinematicModel is declared earlier for the runtime target graph, while its
# SceneModel dependency is defined in this block. Keep the public edge explicit
# after both targets exist.
target_link_libraries(HoroCinematicModel PUBLIC HoroEngine::SceneModel)

target_link_libraries(HoroRuntimeSceneCore PUBLIC HoroEngine::AudioSceneModel HoroEngine::VfxSceneContracts)

include(runtime/renderer/modules/null/Targets.cmake)

if (HORO_BUILD_RENDER_OPENGL)
    include(runtime/renderer/modules/opengl/Targets.cmake)
endif ()

if (HORO_BUILD_RENDER_METAL)
    include(runtime/renderer/modules/metal/Targets.cmake)
endif ()

include(runtime/renderer/modules/d3d12/Targets.cmake)

if (HORO_BUILD_RENDER_VULKAN)
    include(runtime/renderer/modules/vulkan/Targets.cmake)
    if(HORO_BUILD_EDITOR_GUI)
        add_library(HoroSdlVulkanPresentationInternal STATIC
            editor/renderer/vulkan/SdlVulkanPresentationPort.cpp)
        target_compile_features(HoroSdlVulkanPresentationInternal PRIVATE cxx_std_20)
        target_include_directories(HoroSdlVulkanPresentationInternal INTERFACE
            "${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/vulkan")
        target_link_libraries(HoroSdlVulkanPresentationInternal PUBLIC HoroRenderVulkanHostInterface
            PRIVATE HoroEngine::RenderVulkan ${HORO_SDL3_TARGET})
    endif()
endif ()

if (HORO_BUILD_XR_OPENXR AND HORO_BUILD_RENDER_VULKAN)
    include(runtime/xr/openxr/vulkan/Enable2Targets.cmake)
    include(runtime/xr/openxr/vulkan/SwapchainTargets.cmake)
    target_link_libraries(HoroXROpenXRVulkanHostInterface INTERFACE HoroEngine::XRApi)
    target_sources(HoroXROpenXRVulkan PRIVATE
        runtime/xr/openxr/vulkan/OpenXRMultiviewGraph.cpp
        runtime/xr/openxr/vulkan/OpenXRSelectedVulkanBinding.cpp)
endif ()

include(scene/source/PrefabComponentProjectionTargets.cmake)
include(editor/core/project_model/SceneObjectPresentationTargets.cmake)
include(editor/screens/workspace/panels/inspector/navigation/SessionTargets.cmake)

include(scene/source/ConversionTargets.cmake)

include(editor/screens/workspace/prefab/hierarchy/SourceCaptureTargets.cmake)

# Non-installed composition of prefab hierarchy and source capture.
add_library(HoroPrefabHierarchyInternal INTERFACE)
target_link_libraries(HoroPrefabHierarchyInternal INTERFACE HoroEditorPrefabHierarchy HoroEditorPrefabSourceCapture)

include(editor/core/workspace/SessionTargets.cmake)
include(editor/core/workspace/DockRoutingTargets.cmake)

include(editor/core/collider/Targets.cmake)
add_library(HoroEditorPhysicsEditPreparation STATIC
        editor/core/workspace/PhysicsInspectorCommand.cpp
        editor/document/PhysicsInspector.cpp
        editor/document/ColliderEditing.cpp)
add_library(HoroEngine::EditorPhysicsEditPreparation ALIAS HoroEditorPhysicsEditPreparation)
target_compile_features(HoroEditorPhysicsEditPreparation PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPhysicsEditPreparation
        PUBLIC HoroEngine::EditorSceneEditPreparation HoroEngine::EditorColliderPresentation HoroEngine::PhysicsModel
        PRIVATE HoroEngine::PhysicsAuthoring)
set(_horo_physics_edit_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-physics-edit-preparation")
foreach(header IN ITEMS PhysicsInspectorCommand.h PhysicsInspectorRequest.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/core/workspace/${header}"
        "${_horo_physics_edit_headers}/editor/core/workspace/${header}")
endforeach()
target_include_directories(HoroEditorPhysicsEditPreparation INTERFACE "$<BUILD_INTERFACE:${_horo_physics_edit_headers}>")

include(editor/document/WorldDocumentTypesTargets.cmake)
include(editor/document/WorldSourceGeometryTargets.cmake)
include(editor/document/WorldCompositionBrowserTargets.cmake)

add_library(HoroEditorWorldWorkspace STATIC
        editor/document/PartitionedWorldSource.cpp
        editor/document/PartitionedWorldWorkspace.cpp
        editor/document/PartitionedWorldSourceAuthoring.cpp
        editor/document/WorldSourceValidation.cpp
        editor/document/WorldLayerCommands.cpp
        editor/document/PartitionedWorldResidency.cpp
        editor/document/PartitionedWorldObjectInspection.cpp
)
add_library(HoroEngine::EditorWorldWorkspace ALIAS HoroEditorWorldWorkspace)
target_compile_features(HoroEditorWorldWorkspace PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorldWorkspace
    PUBLIC HoroEngine::EditorWorldDocumentTypes HoroEngine::SceneSourceModel
    PRIVATE HoroEditorWorldBrowserInternal HoroEngine::EditorSceneDocument HoroEngine::SceneSource nlohmann_json::nlohmann_json)

add_library(HoroEditorWorldStreamingPreview STATIC
        editor/document/WorldStreamingPreview.cpp
        editor/document/WorldStreamingPreviewHost.cpp
        editor/document/WorldStreamingPreviewRuntime.cpp
)
add_library(HoroEngine::EditorWorldStreamingPreview ALIAS HoroEditorWorldStreamingPreview)
target_compile_features(HoroEditorWorldStreamingPreview PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorldStreamingPreview
    PUBLIC HoroEngine::EditorWorldDocumentTypes HoroEngine::WorldStreaming
    PRIVATE HoroEngine::EditorWorldWorkspace HoroEngine::EditorWorldSourceGeometry)

include(editor/document/RuntimeSceneConversionTargets.cmake)
include(editor/core/document/GameplayInspectionTargets.cmake)

add_subdirectory(editor/update)

add_library(HoroEditorModel INTERFACE)
add_library(HoroEngine::EditorModel ALIAS HoroEditorModel)

target_compile_features(HoroEditorModel INTERFACE cxx_std_20)
target_link_libraries(HoroEditorModel
        INTERFACE
        HoroEditorPrefabHierarchy
        HoroEngine::EditorWorldWorkspace
        HoroEngine::EditorWorldStreamingPreview
        HoroEngine::EditorSceneRuntimeConversion
        HoroEngine::EditorSceneDocument
        HoroEditorScenePresentationValuesInternal
        HoroEditorDocumentRevisionInternal
        HoroEngine::EditorSceneEditPreparation
        HoroEngine::EditorPhysicsEditPreparation
        HoroEngine::EditorNavigationEditPreparation
        HoroEngine::EditorDataBus
        HoroEngine::EditorNavigationDocument
        HoroEngine::EditorNavigationSettingsWorkflow
        HoroEngine::WorldStreaming
        HoroEngine::SceneRuntimeConversion
        HoroEngine::SceneSourceModel
        HoroEngine::NavigationApi
        HoroEngine::Assets
        HoroEngine::Foundation
        HoroEngine::AI
        HoroEngine::Prefab
        HoroEngine::PrefabAuthoring
        HoroEngine::PrefabSceneExpansion
        HoroEngine::SceneModel
        HoroEngine::RuntimeScene
)

add_library(HoroEditorWorldSelectionInternal STATIC editor/project_model/EditorWorldSelection.cpp)
target_compile_features(HoroEditorWorldSelectionInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorldSelectionInternal
    PUBLIC HoroEngine::EditorWorldDocumentTypes HoroEngine::EditorDataBus
    PRIVATE HoroEngine::EditorWorldWorkspace)
set(_horo_world_selection_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-world-selection")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/project_model/EditorWorldSelection.h"
    "${_horo_world_selection_headers}/editor/project_model/EditorWorldSelection.h")
target_include_directories(HoroEditorWorldSelectionInternal PUBLIC "${_horo_world_selection_headers}")

# Application composition above immutable editor metadata and canonical Scene cook owners.
include(application/world_bake/ProjectCaptureTargets.cmake)
add_library(HoroWorldBakeApplication STATIC
        application/world_bake/WorldBakeApplication.cpp
        application/world_bake/WorldBakeCapture.cpp
        application/world_bake/WorldBakePlacement.cpp
        application/world_bake/WorldBakeAdmission.cpp
        application/world_bake/WorldBakeSources.cpp
        application/world_bake/WorldBakeDependencies.cpp
        application/world_bake/WorldBakeCook.cpp
        application/world_bake/WorldBakeCells.cpp
        application/world_bake/WorldBakeReferences.cpp
        application/world_bake/WorldBakeEncoding.cpp)
add_library(HoroEngine::WorldBakeApplication ALIAS HoroWorldBakeApplication)
target_compile_features(HoroWorldBakeApplication PUBLIC cxx_std_20)
target_link_libraries(HoroWorldBakeApplication PUBLIC
        HoroEngine::WorldBakeProjectCapture
        HoroEngine::EditorWorldWorkspace HoroEngine::SceneCellPayload HoroEngine::WorldStreaming HoroEngine::NetworkApi
        HoroEngine::SceneRuntimeConversion HoroEngine::Foundation HoroEngine::AssetCore HoroEngine::ProjectReadFilesApi HoroEngine::ProjectMutationGuard)

# Shared viewport light preparation exposes only its explicit private header seam.
set(HORO_EDITOR_LIGHTING_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/editor_viewport_lighting_headers")
file(MAKE_DIRECTORY "${HORO_EDITOR_LIGHTING_HEADERS}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/EditorViewportLighting.h"
    "${HORO_EDITOR_LIGHTING_HEADERS}/EditorViewportLighting.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/lighting/EditorViewportForwardLighting.h"
    "${HORO_EDITOR_LIGHTING_HEADERS}/EditorViewportForwardLighting.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/EditorViewportMeshReadiness.h"
    "${HORO_EDITOR_LIGHTING_HEADERS}/EditorViewportMeshReadiness.h")

add_library(HoroEditorViewportLightingInternal STATIC
    editor/renderer/lighting/EditorViewportForwardLighting.cpp)
add_library(HoroEngine::EditorViewportLightingInternal ALIAS HoroEditorViewportLightingInternal)
target_compile_features(HoroEditorViewportLightingInternal PUBLIC cxx_std_20)
target_include_directories(HoroEditorViewportLightingInternal PUBLIC "${HORO_EDITOR_LIGHTING_HEADERS}")
target_link_libraries(HoroEditorViewportLightingInternal PUBLIC HoroEngine::RenderApi HoroEngine::EditorViewportResources)

include(editor/renderer/ViewportProjectionTargets.cmake)
include(editor/screens/workspace/panels/game/Targets.cmake)

include(editor/screens/workspace/panels/viewport/Targets.cmake)

include(editor/renderer/ViewportSceneTargets.cmake)
include(editor/physics/Targets.cmake)
include(editor/document/ViewportSnapshotTargets.cmake)
include(editor/document/ViewportPickingTargets.cmake)

add_library(HoroEditorViewportResources STATIC
        editor/renderer/EditorViewportResources.cpp
        editor/renderer/EditorGraphViewportImageCapture.cpp
)
add_library(HoroEngine::EditorViewportResources ALIAS HoroEditorViewportResources)

target_compile_features(HoroEditorViewportResources PUBLIC cxx_std_20)
target_include_directories(HoroEditorViewportResources
        PRIVATE
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>
)
target_link_libraries(HoroEditorViewportResources
        PUBLIC
        HoroEngine::EditorViewportScene
        HoroEngine::RenderFrontend
        PRIVATE HoroRenderFrontendResourceAccessInternal
)

# Editor color behavior owns frontend resources, but never selects a native backend.
set(HORO_EDITOR_VIEWPORT_COLOR_CONTRACT_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/editor_viewport_color_contract_headers")
file(MAKE_DIRECTORY "${HORO_EDITOR_VIEWPORT_COLOR_CONTRACT_HEADERS}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/EditorViewportColorTypes.h"
    "${HORO_EDITOR_VIEWPORT_COLOR_CONTRACT_HEADERS}/EditorViewportColorTypes.h")
add_library(HoroEditorViewportColorContractInternal INTERFACE)
target_include_directories(HoroEditorViewportColorContractInternal INTERFACE "${HORO_EDITOR_VIEWPORT_COLOR_CONTRACT_HEADERS}")
target_link_libraries(HoroEditorViewportColorContractInternal INTERFACE HoroEngine::RenderApi)

set(HORO_EDITOR_VIEWPORT_COLOR_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/editor_viewport_color_headers")
file(MAKE_DIRECTORY "${HORO_EDITOR_VIEWPORT_COLOR_HEADERS}")
foreach(color_header EditorViewportColorPipeline EditorViewportColorGraph EditorViewportDisplayColor)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/${color_header}.h"
        "${HORO_EDITOR_VIEWPORT_COLOR_HEADERS}/${color_header}.h")
endforeach()
add_library(HoroEditorViewportColorInternal STATIC
        editor/renderer/EditorViewportColorPipeline.cpp
        editor/renderer/EditorViewportColorPrograms.cpp
        editor/renderer/EditorViewportColorMaterials.cpp
        editor/renderer/EditorViewportColorHistory.cpp
        editor/renderer/EditorViewportColorGraph.cpp)
target_compile_features(HoroEditorViewportColorInternal PUBLIC cxx_std_20)
target_include_directories(HoroEditorViewportColorInternal PUBLIC "${HORO_EDITOR_VIEWPORT_COLOR_HEADERS}")
target_link_libraries(HoroEditorViewportColorInternal
        PUBLIC HoroEditorViewportColorContractInternal HoroEngine::RenderApi HoroEngine::RenderFrontend
        PRIVATE HoroColorOutputPackageInternal HoroColorOutputShaderRecipeInternal HoroRenderFrontendResourceAccessInternal)

add_library(HoroEditorRenderExtraction STATIC
        editor/document/EditorAssetMeshCache.cpp
        editor/document/EditorRenderExtractionErrors.cpp
        editor/document/EditorViewportSceneExtractor.cpp
        editor/document/EditorViewportScenePreview.cpp
)
add_library(HoroEngine::EditorRenderExtraction ALIAS HoroEditorRenderExtraction)
target_compile_features(HoroEditorRenderExtraction PUBLIC cxx_std_20)
set(_horo_editor_extraction_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-render-extraction")
foreach(header document/EditorAssetMeshCache.h document/EditorRenderExtractionErrors.h document/EditorViewportSceneExtractor.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/${header}"
        "${_horo_editor_extraction_headers}/editor/${header}")
endforeach()
set(_horo_editor_extraction_private_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-render-extraction-private")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/xr/EditorXrTrackingRoot.h"
    "${_horo_editor_extraction_private_headers}/editor/renderer/xr/EditorXrTrackingRoot.h")
target_include_directories(HoroEditorRenderExtraction
        PUBLIC "$<BUILD_INTERFACE:${_horo_editor_extraction_headers}>"
        PRIVATE "${_horo_editor_extraction_private_headers}"
)
target_link_libraries(HoroEditorRenderExtraction
        PUBLIC
        HoroEngine::SceneRenderExtraction
        HoroEngine::EditorViewportScene
        HoroEngine::PrimitiveMesh
        HoroEditorViewportSnapshotInternal
        PRIVATE
        HoroEngine::AssetRuntime HoroEngine::RenderMaterialData
        HoroEditorSceneDocumentSnapshotInternal HoroEditorSceneObjectEditorStateInternal HoroEditorScenePresentationValuesInternal
)

include(editor/screens/workspace/assets/DropPolicyTargets.cmake)

include(editor/screens/workspace/assets/ViewportPlacementTargets.cmake)
include(editor/screens/workspace/assets/PrefabDropGeometryTargets.cmake)

include(editor/xr/Targets.cmake)
include(editor/screens/workspace/viewport/PublicationTargets.cmake)

if (HORO_BUILD_EDITOR_GUI AND HORO_BUILD_RENDER_METAL)
    # Window presentation is shared by the viewport and focused native products.
    # It owns no viewport graph, scene extraction or editor UI behavior.
    add_library(HoroSdlMetalPresentationInternal STATIC editor/renderer/metal/SdlMetalPresentationPort.mm)
    target_compile_features(HoroSdlMetalPresentationInternal PUBLIC cxx_std_20)
    target_compile_options(HoroSdlMetalPresentationInternal PRIVATE -fobjc-arc)
    target_include_directories(HoroSdlMetalPresentationInternal PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(HoroSdlMetalPresentationInternal
            PUBLIC HoroEngine::RenderMetal ${HORO_SDL3_TARGET}
            PRIVATE "-framework AppKit" "-framework Metal" "-framework QuartzCore")
    add_library(HoroEditorViewportMetal STATIC
            editor/renderer/metal/EditorGuiRendererMetal.mm
            editor/renderer/metal/EditorViewportRendererMetal.mm
            editor/renderer/metal/MetalViewportResourceBridge.mm
            editor/renderer/metal/MetalViewportShaders.cpp
            editor/renderer/metal/MetalViewportClusteredLighting.cpp
            editor/renderer/metal/MetalViewportClusteredFrame.cpp
            editor/renderer/metal/MetalViewportClusteredGraph.cpp
            editor/renderer/metal/MetalViewportClusteredExecution.cpp
            editor/renderer/metal/MetalViewportClusteredOverlay.cpp
            editor/renderer/metal/MetalViewportClusteredSelection.cpp
            editor/renderer/metal/EditorViewportBaselineDrawParameters.cpp
    )
    add_library(HoroEngine::EditorViewportMetal ALIAS HoroEditorViewportMetal)

    target_compile_features(HoroEditorViewportMetal PUBLIC cxx_std_20)
    target_compile_options(HoroEditorViewportMetal PRIVATE -fobjc-arc)
    target_include_directories(HoroEditorViewportMetal
            PUBLIC
            ${PROJECT_SOURCE_DIR}/include
            ${CMAKE_CURRENT_SOURCE_DIR}
    )
    target_link_libraries(HoroEditorViewportMetal
            PUBLIC
            HoroEngine::EditorViewportScene
            HoroEngine::EditorViewportResources
            HoroEngine::RenderMetal
            HoroEngine::RenderFrontend
            ${HORO_SDL3_TARGET}
            PRIVATE
            HoroSdlMetalPresentationInternal
            HoroThirdParty::ImGuiMetal
            HoroThirdParty::ImGuiSdl3
            "-framework AppKit"
            "-framework Metal"
            "-framework QuartzCore"
    )
endif ()

# Explicit application-to-Editor ownership contract; never installed or exported to modules.
include(editor/gameplay/SaveBindingTargets.cmake)
set(_horo_editor_play_composition_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-play-composition")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/gameplay/host/EditorPlaySceneComposition.h"
    "${_horo_editor_play_composition_headers}/EditorPlaySceneComposition.h")
add_library(HoroEditorPlaySceneCompositionInternal INTERFACE)
target_compile_features(HoroEditorPlaySceneCompositionInternal INTERFACE cxx_std_20)
target_link_libraries(HoroEditorPlaySceneCompositionInternal INTERFACE HoroEngine::FoundationCore HoroEngine::SceneIdentity)
target_include_directories(HoroEditorPlaySceneCompositionInternal INTERFACE "$<BUILD_INTERFACE:${_horo_editor_play_composition_headers}>")

set(_horo_editor_play_host_headers "${CMAKE_CURRENT_BINARY_DIR}/editor_play_host_headers")
file(MAKE_DIRECTORY "${_horo_editor_play_host_headers}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/gameplay/EditorPlaySceneHost.h" "${_horo_editor_play_host_headers}/EditorPlaySceneHost.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/gameplay/EditorPlayInspection.h"
    "${_horo_editor_play_host_headers}/EditorPlayInspection.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/gameplay/PlaySaveGameplayBinding.h"
    "${_horo_editor_play_host_headers}/PlaySaveGameplayBinding.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/gameplay/EditorPlaySaveRetirement.h"
    "${_horo_editor_play_host_headers}/EditorPlaySaveRetirement.h")
add_library(HoroEditorPlaySceneHostInternal STATIC editor/gameplay/EditorPlaySceneHost.cpp)
target_compile_features(HoroEditorPlaySceneHostInternal PUBLIC cxx_std_20)
target_include_directories(HoroEditorPlaySceneHostInternal INTERFACE "$<BUILD_INTERFACE:${_horo_editor_play_host_headers}>")
target_link_libraries(HoroEditorPlaySceneHostInternal
    PUBLIC HoroEngine::AISceneModel HoroEngine::AssetIdentity HoroEngine::GameplaySceneContracts HoroEditorPlaySceneCompositionInternal
    PRIVATE HoroEditorPlaySaveBindingInternal HoroEngine::RuntimeSceneService HoroEngine::SaveSceneContracts)

# Explicit non-installed workspace-to-application Play composition, with no renderer/native API types.
set(_horo_editor_play_xr_headers "${CMAKE_CURRENT_BINARY_DIR}/editor_play_xr_headers")
include(editor/gameplay/host/PlayStateTargets.cmake)
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/gameplay/host/EditorPlayXrHost.h"
    "${_horo_editor_play_xr_headers}/EditorPlayXrHost.h")
add_library(HoroEditorPlayXrHostInterface INTERFACE)
target_include_directories(HoroEditorPlayXrHostInterface INTERFACE "${_horo_editor_play_xr_headers}")
target_link_libraries(HoroEditorPlayXrHostInterface INTERFACE HoroEditorPlayStateInternal HoroEngine::Input HoroEngine::SceneIdentity)
target_compile_features(HoroEditorPlayXrHostInterface INTERFACE cxx_std_20)

add_library(HoroEditorLanguageProtocolInternal STATIC
        editor/language/LspLifecycle.cpp
        editor/language/LspProtocol.cpp)
target_include_directories(HoroEditorLanguageProtocolInternal PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/editor/language>)
target_link_libraries(HoroEditorLanguageProtocolInternal PUBLIC HoroEngine::Foundation HoroFoundationJsonInternal)

add_library(HoroEditorWorkspaceSplitterInternal STATIC
        editor/screens/workspace/layout/WorkspaceSplitterInteraction.cpp)
target_compile_features(HoroEditorWorkspaceSplitterInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorkspaceSplitterInternal PUBLIC HoroEngine::Input)
set(_horo_workspace_splitter_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-workspace-splitter")
horo_forward_build_header(
    "${CMAKE_CURRENT_SOURCE_DIR}/editor/screens/workspace/layout/WorkspaceSplitterInteraction.h"
    "${_horo_workspace_splitter_headers}/layout/WorkspaceSplitterInteraction.h")
target_include_directories(HoroEditorWorkspaceSplitterInternal INTERFACE "${_horo_workspace_splitter_headers}")

include(editor/localization/Targets.cmake)

include(editor/core/workspace/PresentationTargets.cmake)

add_library(HoroEditorWorkspacePanelRegistry STATIC
        editor/screens/workspace/docking/WorkspacePanelRegistry.cpp)
add_library(HoroEngine::EditorWorkspacePanelRegistry ALIAS HoroEditorWorkspacePanelRegistry)
target_compile_features(HoroEditorWorkspacePanelRegistry PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorkspacePanelRegistry PUBLIC HoroEngine::EditorWorkspacePanelContract)

include(editor/menu/ModelTargets.cmake)

include(editor/status_bar/ModelTargets.cmake)

include(editor/NotificationTargets.cmake)

include(editor/hierarchy/Targets.cmake)

include(editor/ui/Targets.cmake)

include(editor/language/ResultTargets.cmake)
include(editor/screens/workspace/source/NavigationTargets.cmake)
include(editor/screens/workspace/source/SourceTabProjectionTargets.cmake)

add_library(HoroEditorLanguageToolsInternal STATIC
    editor/language/LspConnection.cpp
    editor/language/LspDocumentSync.cpp
    editor/language/LspProcess.cpp
    editor/language/LspRequests.cpp
    editor/language/LspResultProjection.cpp
    editor/language/ProjectLanguageWorkspace.cpp
    editor/language/ClangdProvider.cpp)
target_compile_features(HoroEditorLanguageToolsInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorLanguageToolsInternal
    PUBLIC HoroEditorLanguageProtocolInternal HoroEditorLanguageResultInternal HoroEngine::EditorSourceDocuments HoroEngine::PlatformProcess
    PRIVATE HoroEngine::GameplayBuildRequest)
set(_horo_language_tools_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-language-tools")
foreach(header ClangdProvider.h LspResultProjection.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/language/${header}"
        "${_horo_language_tools_headers}/editor/language/${header}")
endforeach()
target_include_directories(HoroEditorLanguageToolsInternal PUBLIC "$<BUILD_INTERFACE:${_horo_language_tools_headers}>")

include(editor/source_editor/LexingTargets.cmake)
if (HORO_BUILD_EDITOR_GUI OR BUILD_TESTING)
    include(editor/source_editor/ReviewTargets.cmake)
endif ()
add_library(HoroEditorScriptAuthoringInternal STATIC
    editor/language/HoroScriptSyntax.cpp
    editor/source_editor/HoroScriptModuleLanguage.cpp
    editor/source_editor/HoroScriptAuthoringConfig.cpp)
target_compile_features(HoroEditorScriptAuthoringInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorScriptAuthoringInternal
    PUBLIC HoroEditorLanguageResultInternal HoroEditorSourceLexingInternal
    PRIVATE HoroEngine::AssetSourcePublication HoroEngine::EditorSourceDocuments HoroScriptModuleApiMetadataInternal
        HoroThirdParty::Lua nlohmann_json::nlohmann_json)
set(_horo_script_authoring_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-script-authoring")
foreach(header language/HoroScriptSyntax.h
        source_editor/HoroScriptModuleLanguage.h source_editor/HoroScriptAuthoringConfig.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/${header}"
        "${_horo_script_authoring_headers}/editor/${header}")
endforeach()
target_include_directories(HoroEditorScriptAuthoringInternal PUBLIC "$<BUILD_INTERFACE:${_horo_script_authoring_headers}>")

add_library(HoroEditorCollisionSettings STATIC
    editor/physics/ProjectCollisionSettingsStore.cpp
    editor/physics/project/ProjectCollisionTemplate.cpp
    editor/physics/project/CollisionIdentityGeneration.cpp
    editor/physics/CollisionProjectSettingsSession.cpp
    editor/physics/CollisionProjectSettingsCommands.cpp
    editor/physics/CollisionProjectSettingsErrors.cpp
    editor/physics/review/CollisionReferenceReview.cpp
    editor/physics/review/CollisionReviewFreshness.cpp
    editor/physics/review/CollisionSourceInventory.cpp)
add_library(HoroEngine::EditorCollisionSettings ALIAS HoroEditorCollisionSettings)
target_compile_features(HoroEditorCollisionSettings PUBLIC cxx_std_20)
target_link_libraries(HoroEditorCollisionSettings
    PUBLIC HoroEngine::ProjectCollisionSettings HoroEngine::AssetCatalog HoroEngine::EditorSceneDocument
        HoroEngine::SceneIdentity HoroEngine::SceneTriggerBinding
    PRIVATE HoroEngine::ProjectMutationGuard HoroEngine::SceneSource HoroEngine::PhysicsModel)

set(_horo_collision_authoring_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-collision-authoring")
foreach(header CollisionIdentityGeneration.h ProjectCollisionTemplate.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/physics/project/${header}"
        "${_horo_collision_authoring_headers}/editor/physics/project/${header}")
endforeach()
target_include_directories(HoroEditorCollisionSettings INTERFACE "$<BUILD_INTERFACE:${_horo_collision_authoring_headers}>")

add_library(HoroEditorNativeAssetRegistrySource STATIC editor/physics/review/NativeAssetRegistrySource.cpp)
add_library(HoroEngine::EditorNativeAssetRegistrySource ALIAS HoroEditorNativeAssetRegistrySource)
target_compile_features(HoroEditorNativeAssetRegistrySource PUBLIC cxx_std_20)
target_link_libraries(HoroEditorNativeAssetRegistrySource PUBLIC HoroEngine::AssetCatalog
    PRIVATE HoroEngine::ProjectAssetRegistrySource HoroEngine::PlatformProjectReadFiles)

include(editor/ai/BlackboardDocumentTargets.cmake)
include(editor/screens/workspace/ai/blackboard/UsageReviewTargets.cmake)
include(editor/audio/PreviewTargets.cmake)
include(editor/ServiceErrorsTargets.cmake)
include(editor/input/Targets.cmake)
include(editor/settings/Targets.cmake)
include(editor/settings/ProjectSettingsTargets.cmake)
include(editor/project_model/Targets.cmake)
include(editor/modals/Targets.cmake)
include(editor/navigation/ViewportSnapshotTargets.cmake)
include(editor/navigation/BakeTargets.cmake)
include(editor/screens/workspace/prefab/ReviewContractTargets.cmake)
include(editor/screens/workspace/prefab/CreationIntentTargets.cmake)
include(editor/screens/workspace/prefab/Targets.cmake)
include(editor/screens/workspace/terrain/Targets.cmake)
include(editor/screens/workspace/assets/browser/Targets.cmake)
include(editor/gameplay/RegistryTargets.cmake)
include(editor/gameplay/PlayTargets.cmake)

include(editor/screens/workspace/ai/decisions/Targets.cmake)
include(editor/screens/workspace/panels/inspector/Targets.cmake)
include(editor/core/animation/PropertyBindingTargets.cmake)
include(editor/core/ServiceRegistryTargets.cmake)
include(editor/ServiceComposition.cmake)

add_library(HoroEditorPresentationSurfaceInternal STATIC
        editor/renderer/surface/EditorPresentationSurface.cpp
)
target_compile_features(HoroEditorPresentationSurfaceInternal PUBLIC cxx_std_20)
# Deliberately non-installed host/test seam; no repository-wide source visibility.
target_include_directories(HoroEditorPresentationSurfaceInternal PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/surface)
target_link_libraries(HoroEditorPresentationSurfaceInternal PUBLIC HoroEngine::RenderSurface)

if (HORO_BUILD_RENDER_OPENGL AND (HORO_BUILD_EDITOR_GUI OR HORO_ENABLE_GPU_SMOKE_TESTS))
    # Only the deliberately shared presentation contracts are visible across these
    # non-installed targets. Backend implementation headers remain private.
    set(opengl_presentation_internal_root "${CMAKE_CURRENT_BINARY_DIR}/internal/opengl-presentation")
    file(MAKE_DIRECTORY "${opengl_presentation_internal_root}")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/modules/opengl/OpenGLBackendModule.h"
        "${opengl_presentation_internal_root}/OpenGLBackendModule.h")
    add_library(HoroOpenGLPresentationContractInternal INTERFACE)
    target_include_directories(HoroOpenGLPresentationContractInternal INTERFACE "${opengl_presentation_internal_root}")
    target_link_libraries(HoroOpenGLPresentationContractInternal INTERFACE HoroEngine::RenderBackendRegistry)

    set(sdl_presentation_internal_root "${CMAKE_CURRENT_BINARY_DIR}/internal/sdl-presentation")
    file(MAKE_DIRECTORY "${sdl_presentation_internal_root}")
    # Forward only this deliberate internal contract. Compiling the canonical
    # header keeps template coverage attached to its source, not a staged copy.
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/opengl/SdlOpenGLPresentationPort.h"
        "${sdl_presentation_internal_root}/SdlOpenGLPresentationPort.h")
    add_library(HoroSdlOpenGLPresentationInternal STATIC editor/renderer/opengl/SdlOpenGLPresentationPort.cpp)
    target_compile_features(HoroSdlOpenGLPresentationInternal PUBLIC cxx_std_20)
    target_include_directories(HoroSdlOpenGLPresentationInternal PUBLIC "${sdl_presentation_internal_root}")
    target_link_libraries(HoroSdlOpenGLPresentationInternal
            PUBLIC HoroOpenGLPresentationContractInternal ${HORO_SDL3_TARGET}
            PRIVATE HoroThirdParty::Glad HoroOpenGLHostAdmissionInternal)
endif ()

if (HORO_BUILD_EDITOR_GUI AND HORO_BUILD_RENDER_VULKAN AND TARGET HoroThirdPartyImGuiVulkan)
    add_library(HoroEditorVulkanGuiInternal STATIC
        editor/renderer/vulkan/EditorGuiRendererVulkan.cpp
        editor/renderer/vulkan/EditorGuiRendererVulkanRecording.cpp
        editor/renderer/vulkan/EditorGuiRendererVulkanResources.cpp)
    target_sources(HoroEditorVulkanGuiInternal PRIVATE
        editor/renderer/vulkan/SdlVulkanPresentationPort.cpp
        editor/renderer/vulkan/EditorViewportRendererVulkan.cpp
        editor/renderer/vulkan/EditorViewportVulkanExecution.cpp
        editor/renderer/vulkan/EditorViewportVulkanRasterGraph.cpp
        editor/renderer/vulkan/EditorViewportVulkanCanvas.cpp
        editor/renderer/vulkan/EditorViewportVulkanCanvasProjection.cpp
        editor/renderer/vulkan/EditorViewportVulkanColor.cpp
        editor/renderer/vulkan/EditorViewportVulkanDynamicResolution.cpp
        editor/renderer/vulkan/EditorViewportVulkanShadows.cpp
        editor/renderer/vulkan/EditorViewportVulkanLighting.cpp
        editor/renderer/vulkan/EditorViewportVulkanXr.cpp
        editor/renderer/vulkan/EditorViewportVulkanPipeline.cpp
        editor/renderer/vulkan/EditorViewportVulkanUniforms.cpp
        editor/renderer/vulkan/EditorViewportVulkanOverlayResources.cpp
        editor/renderer/vulkan/EditorViewportVulkanOverlays.cpp)
    target_compile_features(HoroEditorVulkanGuiInternal PRIVATE cxx_std_20)
    target_include_directories(HoroEditorVulkanGuiInternal PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(HoroEditorVulkanGuiInternal
        PUBLIC HoroRenderVulkanHostInterface HoroEngine::RenderFrontend HoroEditorVulkanShaderInternal HoroEngine::EditorViewportResources
        PRIVATE HoroRenderFrontendResourceAccessInternal HoroRenderGraphTemplateInterface HoroEditorViewportColorInternal HoroColorOutputPackageInternal HoroEngine::RenderVulkan HoroThirdParty::ImGuiVulkan HoroThirdParty::ImGuiSdl3)
    set(_horo_editor_vulkan_xr_headers "${CMAKE_CURRENT_BINARY_DIR}/editor_vulkan_xr_host_headers")
    file(MAKE_DIRECTORY "${_horo_editor_vulkan_xr_headers}")
    # Forward this deliberate internal contract so source and App consumers share
    # the canonical borrowed mirror value without copying its declaration.
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/vulkan/host/EditorVulkanXrViewportAccess.h"
        "${_horo_editor_vulkan_xr_headers}/EditorVulkanXrViewportAccess.h")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/vulkan/host/EditorVulkanXrMirrorProjection.h"
        "${_horo_editor_vulkan_xr_headers}/EditorVulkanXrMirrorProjection.h")
    add_library(HoroEditorVulkanXrHostInterface INTERFACE)
    target_include_directories(HoroEditorVulkanXrHostInterface INTERFACE "${_horo_editor_vulkan_xr_headers}")
    target_link_libraries(HoroEditorVulkanXrHostInterface INTERFACE HoroEditorVulkanGuiInternal)
endif ()

if (HORO_BUILD_EDITOR_GUI AND HORO_BUILD_RENDER_OPENGL)
    add_library(HoroEditorViewportOpenGL STATIC
            editor/renderer/opengl/EditorGuiRendererOpenGL.cpp
            editor/renderer/opengl/OpenGLViewportResourceBridge.cpp
            editor/renderer/opengl/OpenGLStateSnapshot.cpp
            editor/renderer/opengl/EditorViewportRendererOpenGL.cpp
            editor/renderer/opengl/OpenGLViewportImageCapture.cpp
            editor/renderer/opengl/EditorViewportPreparedFrameOpenGL.cpp
    )
    add_library(HoroEngine::EditorViewportOpenGL ALIAS HoroEditorViewportOpenGL)

    target_compile_features(HoroEditorViewportOpenGL PUBLIC cxx_std_20)
    target_include_directories(HoroEditorViewportOpenGL
            PUBLIC
            ${PROJECT_SOURCE_DIR}/include
            PRIVATE
            ${PROJECT_SOURCE_DIR}/src
    )
    target_compile_definitions(HoroEditorViewportOpenGL PRIVATE GL_SILENCE_DEPRECATION)
    target_link_libraries(HoroEditorViewportOpenGL
            PUBLIC
            HoroEngine::EditorViewportScene
            HoroEngine::EditorViewportResources
            HoroEngine::RenderOpenGL
            HoroEngine::RenderFrontend
            HoroSdlOpenGLPresentationInternal
            ${HORO_SDL3_TARGET}
            PRIVATE
            HoroThirdParty::Glad
            HoroThirdParty::ImGuiOpenGL
            HoroThirdParty::ImGuiSdl3
    )

endif ()

if (HORO_BUILD_INPUT_SDL3)
    add_library(HoroInputSdl STATIC
            runtime/input/sdl/SdlInputBackend.cpp
    )
    add_library(HoroEngine::InputSdl ALIAS HoroInputSdl)
    target_compile_features(HoroInputSdl PUBLIC cxx_std_20)
    target_include_directories(HoroInputSdl PUBLIC ${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/src)
    target_link_libraries(HoroInputSdl PUBLIC HoroEngine::Input PRIVATE ${HORO_SDL3_TARGET})
endif ()

if (HORO_BUILD_EDITOR_GUI)
    include(editor/menu/PlatformTargets.cmake)
    include(editor/modals/asset_import/Targets.cmake)
    include(editor/modals/build_release/PresentationTargets.cmake)
    include(editor/modals/settings/PresentationTargets.cmake)
    include(editor/screens/workspace/world/PresentationTargets.cmake)
    include(editor/screens/workspace/panels/world_composition/Targets.cmake)
    include(editor/modals/gameplay_behavior/PresentationTargets.cmake)
    include(editor/modals/play_topology/PresentationTargets.cmake)
    include(editor/modals/save_load/PresentationTargets.cmake)
    include(editor/modals/scene_compare/PresentationTargets.cmake)
    include(editor/modals/source_document/PresentationTargets.cmake)
    include(editor/screens/workspace/panels/inspector/physics/PresentationTargets.cmake)
    include(editor/screens/workspace/panels/viewport/navigation/OverlayTargets.cmake)
    include(editor/modals/prefab_review/Targets.cmake)
    include(editor/modals/prefab_creation/Targets.cmake)
    include(editor/screens/workspace/pcg/preview/Targets.cmake)
    include(editor/screens/workspace/terrain/PresentationTargets.cmake)
    include(editor/source_editor/PresentationTargets.cmake)
    include(editor/source_editor/WidgetTargets.cmake)
    include(editor/screens/workspace/source/PresentationTargets.cmake)
    include(editor/screens/workspace/panels/global_dock/Targets.cmake)
    include(editor/design_system/components/SnackbarTargets.cmake)
    include(editor/status_bar/PresentationTargets.cmake)
    include(editor/screens/workspace/panels/hierarchy/ProjectionTargets.cmake)
    include(editor/screens/workspace/panels/hierarchy/PresentationTargets.cmake)
    include(editor/screens/workspace/panels/inspector/contributions/Targets.cmake)
    include(editor/screens/workspace/panels/input_mapping/Targets.cmake)
    include(editor/screens/workspace/ui_canvas/PresentationTargets.cmake)
    include(editor/screens/workspace/sequence/PresentationTargets.cmake)
    include(editor/screens/workspace/panels/game/InspectionTargets.cmake)
    include(editor/screens/workspace/panels/game/PresentationTargets.cmake)
    include(editor/screens/workspace/ai/decisions/graph/CanvasTargets.cmake)
    include(editor/screens/workspace/ai/decisions/panels/AuthoringViewTargets.cmake)
    include(editor/screens/workspace/ai/blackboard/PresentationTargets.cmake)
    include(editor/screens/workspace/ai/queries/AuthoringTargets.cmake)
    include(editor/screens/workspace/ai/queries/SourceTargets.cmake)
    include(editor/widgets/theme/LiveReloadTargets.cmake)
    include(editor/screens/ScreenHostTargets.cmake)
    include(editor/screens/StartupViewTargets.cmake)
    include(editor/screens/project_creation/ViewTargets.cmake)
    include(editor/screens/StartupScreenTargets.cmake)
    include(editor/screens/workspace/panels/accessibility/Targets.cmake)
    include(editor/screens/workspace/toolbar/Targets.cmake)
    include(editor/xr/ControlsViewTargets.cmake)
    include(editor/xr/PanelViewTargets.cmake)
    include(editor/navigation/PresentationTargets.cmake)

    add_library(HoroGui STATIC
            editor/xr/EditorXRSimulatorPanel.cpp
            editor/design_system/components/EditorUiSurfaceIdentity.cpp
            editor/screens/workspace/prefab/workspace/EditorWorkspaceControllerPrefabs.cpp
            editor/screens/workspace/terrain/workspace/EditorWorkspaceControllerTerrain.cpp
            editor/screens/workspace/terrain/workspace/EditorWorkspaceViewTerrain.cpp
            editor/screens/workspace/terrain/foliage/FoliagePaletteTab.cpp
            editor/screens/workspace/terrain/workspace/EditorWorkspaceControllerTerrainTools.cpp
            editor/screens/workspace/terrain/workspace/EditorWorkspaceControllerTerrainCook.cpp
            editor/screens/workspace/terrain/workspace/EditorWorkspaceControllerTerrainAssets.cpp
            editor/screens/workspace/terrain/workspace/EditorWorkspaceScreenTerrain.cpp
            editor/screens/workspace/panels/viewport/sources/ViewportTerrainSource.cpp
            editor/screens/workspace/prefab/workspace/EditorWorkspaceControllerPrefabDocuments.cpp
            editor/screens/workspace/prefab/workspace/EditorWorkspaceViewPrefabDocument.cpp
            editor/screens/workspace/panels/hierarchy/HierarchyPanel.cpp
            editor/screens/workspace/panels/inspector/edits/InspectorPrefabSelection.cpp
            editor/screens/workspace/panels/inspector/contributions/InspectorContributionView.cpp
            editor/screens/workspace/panels/inspector/InspectorPanel.cpp
            editor/screens/workspace/panels/inspector/physics/InspectorPanelPhysics.cpp
            editor/screens/workspace/panels/inspector/add_component/AddComponentMenu.cpp
            editor/screens/workspace/panels/inspector/physics/editing/PhysicsInspectorSession.cpp
            editor/screens/workspace/panels/input_mapping/InputMappingPanel.cpp
            editor/screens/workspace/panels/accessibility/AccessibilityContrastPanel.cpp
            editor/screens/workspace/panels/game/GamePanel.cpp
            editor/screens/workspace/panels/world_composition/WorldCompositionTab.cpp
            editor/screens/workspace/panels/viewport/ViewportPanel.cpp
            editor/screens/workspace/panels/viewport/ViewportStreamingPreview.cpp
            editor/screens/workspace/docking/DefaultWorkspacePanels.cpp
            editor/screens/workspace/docking/GlobalDockWorkspaceView.cpp
            editor/screens/workspace/panels/global_dock/GlobalDockBuiltInPanes.cpp
            editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserWorkspaceCommand.cpp
            editor/screens/workspace/panels/global_dock/panes/platform/PlatformDiagnosticsPane.cpp
            editor/screens/workspace/EditorWorkspaceController.cpp
        editor/screens/workspace/project_settings/EditorWorkspaceControllerAudio.cpp
        editor/screens/workspace/project_settings/EditorWorkspaceControllerCollision.cpp
        editor/screens/workspace/navigation/EditorWorkspaceControllerNavigationSettings.cpp
        editor/screens/workspace/prefab/workspace/EditorWorkspaceControllerPrefabSettings.cpp
            editor/screens/workspace/scene/EditorWorkspaceControllerScenePersistence.cpp
            editor/screens/workspace/viewport/EditorWorkspaceControllerViewportEditing.cpp
            editor/screens/workspace/world/EditorWorkspaceControllerWorldSources.cpp
            editor/screens/workspace/assets/EditorWorkspaceControllerAssetInstantiation.cpp
            editor/screens/workspace/assets/browser/commands/EditorWorkspaceControllerContentBrowserCommands.cpp
            editor/screens/workspace/docking/EditorWorkspaceControllerDockCommands.cpp
            editor/screens/workspace/assets/EditorWorkspaceControllerSceneAssets.cpp
            editor/screens/workspace/scene/EditorWorkspaceControllerSceneRecovery.cpp
            editor/screens/workspace/inspection/EditorWorkspaceControllerSceneProjection.cpp
            editor/screens/workspace/viewport/EditorWorkspaceControllerCamera.cpp
            editor/screens/workspace/gameplay/EditorWorkspaceControllerPlay.cpp
            editor/screens/workspace/inspection/EditorWorkspaceControllerDebugCapture.cpp
            editor/screens/workspace/commands/routing/EditorWorkspaceControllerCommandRouting.cpp
            editor/screens/workspace/commands/WorkspaceAiAuthoringCommand.cpp
            editor/screens/workspace/commands/WorkspaceAiHistoryTarget.cpp
            editor/screens/workspace/source/EditorWorkspaceControllerSourcePersistence.cpp
            editor/screens/workspace/source/EditorWorkspaceControllerSourceCommands.cpp
            editor/screens/workspace/source/EditorWorkspaceControllerSourceLanguage.cpp
            editor/screens/workspace/commands/routing/EditorWorkspaceControllerCommands.cpp
            editor/screens/workspace/scene/EditorWorkspaceControllerComponentCommands.cpp
            editor/screens/workspace/extensions/EditorWorkspaceControllerInspectorContributions.cpp
            editor/screens/workspace/extensions/EditorWorkspaceControllerInspectorApproval.cpp
        editor/screens/workspace/navigation/EditorWorkspaceControllerNavigationInspector.cpp
        editor/screens/workspace/project_settings/EditorWorkspaceControllerPhysics.cpp
            editor/screens/workspace/viewport/EditorWorkspaceControllerViewportCommands.cpp
            editor/screens/workspace/assets/browser/EditorWorkspaceControllerContentBrowser.cpp
            editor/screens/workspace/assets/browser/commands/EditorWorkspaceControllerContentBrowserGameplay.cpp
            editor/screens/workspace/assets/browser/commands/EditorWorkspaceControllerContentBrowserAssetOperations.cpp
            editor/screens/workspace/assets/browser/commands/EditorWorkspaceControllerContentBrowserSourceOperations.cpp
            editor/screens/workspace/sequence/EditorWorkspaceControllerSequence.cpp
            editor/screens/workspace/sequence/SequenceSceneRecording.cpp
            editor/screens/workspace/sequence/SequenceAssetPublication.cpp
            editor/screens/workspace/ai/queries/EditorWorkspaceEnvironmentQuery.cpp
            editor/screens/workspace/ai/queries/EditorWorkspaceEnvironmentQueryDocument.cpp
            editor/screens/workspace/ai/queries/EditorWorkspaceEnvironmentQueryExternal.cpp
            editor/screens/workspace/ai/queries/EditorWorkspaceEnvironmentQueryRecovery.cpp
            editor/screens/workspace/ai/decisions/EditorWorkspaceDecisionGraph.cpp
            editor/screens/workspace/ai/decisions/EditorWorkspaceDecisionGraphRecovery.cpp
            editor/screens/workspace/ai/decisions/EditorWorkspaceDecisionGraphConflict.cpp
            editor/screens/workspace/ai/decisions/graph/EditorWorkspaceViewDecisionGraph.cpp
            editor/screens/workspace/ai/decisions/EditorWorkspaceUtilityGraph.cpp
            editor/screens/workspace/ai/blackboard/EditorWorkspaceControllerBlackboard.cpp
            editor/screens/workspace/ai/blackboard/EditorWorkspaceBlackboardRecovery.cpp
            editor/screens/workspace/pcg/EditorWorkspaceControllerPCG.cpp
            editor/screens/workspace/ui_canvas/EditorWorkspaceViewUiCanvas.cpp
            editor/screens/workspace/ui_canvas/EditorWorkspaceControllerUiCanvas.cpp
            editor/screens/workspace/world/EditorWorkspaceControllerWorldComposition.cpp
            editor/screens/workspace/world/EditorWorkspaceControllerWorldStreaming.cpp
            editor/screens/workspace/world/EditorWorkspaceControllerWorldBake.cpp
            editor/screens/workspace/source/EditorSourceReviewCommands.cpp
            editor/screens/workspace/source/EditorWorkspaceViewSource.cpp
            editor/screens/workspace/screen/EditorWorkspaceInputRouting.cpp
            editor/screens/workspace/pcg/EditorWorkspaceControllerPCGPreview.cpp
            editor/screens/workspace/pcg/EditorWorkspaceViewPCG.cpp
            editor/pcg/PCGAuthoringInspector.cpp
            editor/screens/workspace/sequence/EditorWorkspaceViewSequence.cpp
            editor/screens/workspace/ai/blackboard/EditorWorkspaceViewBlackboard.cpp
            editor/screens/workspace/EditorWorkspaceView.cpp
            editor/screens/workspace/EditorWorkspaceViewModel.cpp
            editor/screens/workspace/extensions/ExtensionRecoveryView.cpp
            editor/screens/workspace/extensions/activity/ExtensionActivityView.cpp
            editor/screens/workspace/extensions/activity/ExtensionActivityPlot.cpp
            editor/screens/workspace/EditorWorkspaceScreen.cpp
            editor/screens/workspace/screen/EditorWorkspaceScreenXr.cpp
            editor/screens/workspace/screen/EditorWorkspaceScreenActions.cpp
            editor/screens/workspace/screen/SourceDocumentCloseActions.cpp
            editor/screens/workspace/screen/EditorWorkspaceScreenComposition.cpp
            editor/screens/workspace/project_settings/EditorWorkspaceScreenProjectSettings.cpp
            editor/screens/workspace/project_settings/PlatformProjectSettingsOwner.cpp
            editor/screens/workspace/screen/EditorWorkspaceScreenLifecycle.cpp
    )

    add_library(HoroEngine::Gui ALIAS HoroGui)
    target_link_libraries(HoroGui
        PUBLIC HoroEngine::GuiScreenHost HoroEngine::EditorStartupScreens HoroEditorGlobalDockContract HoroEngine::EditorNavigationBakeWorkspace
            HoroEngine::EditorWorkspacePanelContract HoroEngine::EditorSnackbar HoroEditorGuiContext HoroEditorSettingsPresentationInternal
        PRIVATE HoroGuiScreenHostSupportInternal HoroEditorMenuPlatformInternal HoroEditorThemeLiveReloadInternal
            HoroEditorNavigationBakePresentationInternal HoroEngine::EditorNavigationViewportAccess
            HoroEditorWorkspaceToolbarInternal HoroEditorViewportSurfaceInternal
            HoroEditorStatusBarInternal HoroEditorHierarchyProjectionInternal
            HoroEditorHierarchyPresentationInternal HoroEditorInspectorEditSessionInternal
            HoroEditorInspectorComponentViewInternal HoroEditorNavigationInspectorPresentationInternal
            HoroEditorGameInspectionInternal HoroEditorGamePanelPresentationInternal HoroEditorGlobalDockAssetViewInternal
            HoroEditorWorldCompositionPresentationInternal HoroEditorAiAuthoringWidgetsInternal HoroEditorNumberParsingInternal
            HoroEditorSourceDocumentViewInternal HoroEditorUiCanvasPresentationInternal HoroEditorDecisionCanvasInternal
            HoroEditorSourceNavigationInternal HoroEditorSourceWorkspaceProjectionInternal
            HoroEditorDecisionAuthoringViewInternal HoroEditorBlackboardPresentationInternal
            HoroEditorBlackboardUsageReviewInternal
            HoroEditorEnvironmentQueryAuthoringInternal HoroEditorEnvironmentQuerySourceInternal
            HoroEditorSequenceDocumentViewInternal
            HoroEditorScenePersistenceValuesInternal HoroEditorSceneFileWatchInternal
            HoroEngine::EditorSceneDocument HoroEngine::EditorPhysicsEditPreparation
            HoroEditorXrSceneInternal HoroEditorWorkspaceViewportPublicationInternal
            HoroEditorInputMappingPresentationInternal
            HoroEditorWorkspaceDockRoutingInternal HoroEditorViewportInteractionInternal HoroEditorInputActionsInternal
            HoroEditorTransformGizmoGeometryInternal HoroEditorTransformGizmoControllerInternal
            HoroEditorViewportCaptureInternal HoroEditorViewportNavigationInternal)
    target_link_libraries(HoroGui PRIVATE HoroEditorPrefabDocumentCommandsInternal HoroEditorPrefabReviewContractsInternal
        "$<LINK_ONLY:HoroEditorAccessibilityContrastViewInternal>"
        HoroEditorViewportPlayCaptionsInternal HoroEditorXRSimulatorPanelViewInternal)
    # The host already has private access to its pane headers and presentation contracts.
    horo_editor_dock_targets(_horo_dock_pane_targets)
    list(REMOVE_ITEM _horo_dock_pane_targets HoroEditorGlobalDockAssetViewInternal HoroEditorAssetBrowserInteractionInternal)
    foreach(pane_target IN LISTS _horo_dock_pane_targets)
        target_link_libraries(HoroGui PRIVATE "$<LINK_ONLY:${pane_target}>")
    endforeach()
    target_link_libraries(HoroGui PRIVATE HoroEditorDecisionGraphModelInternal HoroEditorDecisionGraphHistoryInternal
        HoroEditorDecisionLayoutStorageInternal HoroEditorDecisionSaveJournalInternal HoroEditorDecisionSubtreeInternal
        HoroEngine::PlatformServices HoroEngine::DecisionCookHost
        HoroEngine::AISceneIntegration HoroEngine::AISightIntegration)
    target_link_libraries(HoroGui PUBLIC HoroEngine::EditorXRSimulatorModel)
    target_link_libraries(HoroGui PRIVATE HoroUiInspectorInternal
        "$<LINK_ONLY:HoroEditorInspectorRegistryInternal>" "$<LINK_ONLY:HoroEditorInspectorFieldsInternal>"
        HoroEngine::ScenePrefabProjection HoroEditorPrefabSourceCapture)
    target_link_libraries(HoroGui PRIVATE HoroFoundationJsonInternal)
    target_link_libraries(HoroGui PRIVATE HoroEngine::ExtensionMarketplace)
    target_link_libraries(HoroGui PRIVATE HoroEditorAuthoringSourceMergeInternal)
    target_link_libraries(HoroGui PRIVATE HoroEditorControlMetadataInternal HoroEditorGuiLiveApi
        HoroEditorMicrophoneControls
        HoroEditorWorldSourceViewportInternal
        HoroEditorViewportLightMarkersInternal
        HoroEditorViewportProjectionInternal HoroEditorViewportPickingInternal
        HoroEditorAssetDropPolicyInternal HoroEditorAssetViewportPlacementInternal HoroEditorPrefabDropGeometryInternal
        HoroEngine::ScenePrimitiveCatalog)
    target_link_libraries(HoroGui PRIVATE
        "$<LINK_ONLY:HoroEditorInspectorContributionProjectionInternal>"
        "$<LINK_ONLY:HoroEditorInspectorContributionViewInternal>"
        "$<LINK_ONLY:HoroEditorExtensionFormResourcesInternal>"
        HoroEditorNavigationOverlayInternal
        "$<LINK_ONLY:HoroEditorViewportPresentationInternal>")
    target_link_libraries(HoroGui PRIVATE "$<LINK_ONLY:HoroEditorSceneDocumentValidationInternal>")
    target_link_libraries(HoroGui PRIVATE HoroEngine::RuntimeUi HoroEngine::AudioSceneExtraction
        HoroEditorUpdateSessionInternal HoroEditorGameplayBehaviorModalInternal HoroEditorPrefabReviewModalInternal
        HoroEditorPrefabCreationModalInternal
        HoroEditorPlaySceneCompositionInternal HoroEditorSaveLoadManagerModalInternal HoroEditorSceneConflictCompareModalInternal
        HoroEditorPCGWorkspaceModelInternal HoroEditorPCGPreviewSandboxInternal HoroEditorPCGPreviewPresentationInternal
        HoroEditorFoliagePalettePresentationInternal HoroEditorTerrainAssetCreationModalInternal
        "$<LINK_ONLY:HoroEditorBuildReleasePresentationInternal>"
        "$<LINK_ONLY:HoroEditorWorldLayerPresentationInternal>"
        "$<LINK_ONLY:HoroEditorPlayTopologyModalInternal>"
        "$<LINK_ONLY:HoroEditorSourceDocumentCloseModalInternal>"
        "$<LINK_ONLY:HoroEditorPhysicsInspectorPresentationInternal>"
        "$<LINK_ONLY:HoroEditorNavigationInspectorSessionInternal>")

    target_compile_features(HoroGui PUBLIC cxx_std_20)
    # sccache expands Ninja's response file before spawning cl.exe. HoroGui's
    # staged include paths exceed the Windows command-line limit (error 206).
    if(MSVC AND CMAKE_GENERATOR MATCHES "^Ninja" AND CMAKE_CXX_COMPILER_LAUNCHER MATCHES "sccache")
        set_property(TARGET HoroGui PROPERTY CXX_COMPILER_LAUNCHER "")
    endif()
    target_include_directories(HoroGui
            PRIVATE
            ${PROJECT_SOURCE_DIR}/vendor/stb
            ${PROJECT_SOURCE_DIR}/vendor/pfd
            ${HORO_GENERATED_DIR}
    )
    target_compile_definitions(HoroGui
            PRIVATE
            GL_SILENCE_DEPRECATION
            HORO_ENGINE_VERSION_STRING="${PROJECT_VERSION}"
    )
    target_link_libraries(HoroGui
        PUBLIC HoroEngine::TerrainAuthoringApplication
        PRIVATE HoroEditorTerrainDocumentHostInternal HoroEditorTerrainViewportGeometryInternal HoroEditorTerrainViewportToolInternal)
    target_link_libraries(HoroGui PUBLIC HoroEditorSourceReviewInternal PRIVATE HoroEditorSourceWidgetInternal)
    target_link_libraries(HoroGui PRIVATE HoroEngine::ProjectAssetImportApplication HoroEngine::TerrainAuthoring HoroEngine::PlayTopologyApplication)
# Existing workspace view-model consumers require the same unchanged Play-state declaration.
target_link_libraries(HoroGui PUBLIC HoroEditorPlayXrHostInterface HoroEditorPrefabStageInternal)
    target_link_libraries(HoroGui
            PUBLIC
            HoroEngine::EditorDesignSystem
            HoroEngine::EditorSequenceTimeline
            HoroEngine::EditorWorkspacePanelRegistry
            HoroEngine::EditorHierarchyModel
            HoroEditorViewportStateInternal
            HoroEditorSelectionStateInternal
            HoroEditorWorldSelectionInternal
            HoroEngine::EditorMenuModel
            HoroEngine::EditorStatusBarModel
            HoroEngine::EditorNotifications
            HoroEngine::CinematicCameraRuntime
            HoroEngine::Foundation
            HoroThirdParty::ImGui
            PRIVATE
            HoroEngine::EditorRenderExtraction
            HoroEngine::EditorUiTable
            HoroEditorWorkspaceSplitterInternal
            HoroEngine::VisualAccessibility
            nlohmann_json::nlohmann_json
    )

    # Workspace screens compose individual authoring and Play services. Their
    # implementation dependencies do not become part of the GUI usage surface.
    target_link_libraries(HoroGui PRIVATE
        HoroEngine::Application HoroEngine::Assets HoroEngine::EditorAudioPreview HoroEngine::EditorBlackboardDocument
        HoroEngine::EditorEngineEventBridge HoroEngine::EditorLocalization HoroEngine::EditorModalHost
        HoroEngine::EditorPCGDocumentSessions HoroEditorPresentationContracts HoroEngine::EditorProjectCreation
        HoroEngine::EditorProjectIntegrity HoroEngine::EditorProjectOpen HoroEngine::EditorRecentProjects
        HoroEngine::EditorServiceRegistry HoroEngine::EditorSettings HoroEngine::EditorUiCanvasDocument
        HoroEngine::EditorUiInspectorResources HoroEngine::EditorWelcome HoroEngine::EditorWorkspaceLayout
        HoroEngine::EditorWorkspaceReadSources HoroEngine::EditorWorldStreamingPreview
        HoroEngine::GameplayBuild HoroEngine::Input HoroEngine::NetworkDebuggerApplication HoroEngine::PlatformServicesAuthoring
        HoroEngine::ProjectCollisionSettings HoroEngine::ProjectMutationGuard HoroEngine::ProjectReadFilesApi
        HoroEngine::SaveManagerProjection HoroEngine::SceneRuntimeConversion HoroEngine::WorldBakeApplication
        HoroEngine::WorldBakeProjectCapture
        HoroEditorPlaySessionInternal HoroEditorProjectGameplayRegistryInternal
        "$<LINK_ONLY:HoroEditorContentBrowserModelInternal>" "$<LINK_ONLY:HoroEditorScriptAuthoringInternal>"
        "$<LINK_ONLY:HoroPrefabDocumentSessionInternal>" "$<LINK_ONLY:HoroEditorPrefabApplyInternal>"
        "$<LINK_ONLY:HoroEditorPrefabAssetPreviewInternal>" "$<LINK_ONLY:HoroEditorPrefabCreationInternal>")

    target_link_libraries(HoroGui PRIVATE HoroEngine::PlatformDesktop)
    include("${PROJECT_SOURCE_DIR}/cmake/HoroEditorRuntimeConsole.cmake")
endif ()

include(extensions/SchemaTargets.cmake)
include(extensions/manifest/EditorFormTargets.cmake)
include(extensions/manifest/EditorIconTargets.cmake)

include(extensions/HostTargets.cmake)

add_library(HoroExtensionLuaBindings STATIC extensions/script/LuaExtensionServiceBinding.cpp)
add_library(HoroEngine::ExtensionLuaBindings ALIAS HoroExtensionLuaBindings)
target_compile_features(HoroExtensionLuaBindings PUBLIC cxx_std_20)
target_link_libraries(HoroExtensionLuaBindings PUBLIC HoroExtensions PRIVATE HoroThirdParty::Lua)

include(extensions/marketplace/Targets.cmake)

# Deliberate non-installed interface: only package host composition targets share these verified staging mechanics.
add_library(HoroPackageContentStagingInternal STATIC packages/host_support/PackageContentStaging.cpp)
target_compile_features(HoroPackageContentStagingInternal PUBLIC cxx_std_20)
target_include_directories(HoroPackageContentStagingInternal PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/packages/host_support>")
target_link_libraries(HoroPackageContentStagingInternal PUBLIC HoroEngine::PackageSecurity)

# Application-owned package-to-extension composition; neither package verification nor the native host owns the other's lifecycle.
include(packages/lifecycle/ActivationTypesTargets.cmake)
add_library(HoroPackageLifecycle STATIC
        packages/lifecycle/PackageLifecycle.cpp
        packages/lifecycle/PackageActivationCandidates.cpp
        packages/lifecycle/PackageActivationComposition.cpp
        packages/lifecycle/PackageModuleHost.cpp
        packages/lifecycle/PackageModuleCandidate.cpp
        packages/lifecycle/PackageModuleComposition.cpp
        packages/lifecycle/PackageModuleRetirementQueue.cpp
        packages/lifecycle/NativePackageModuleHost.cpp
        packages/lifecycle/ScriptPackageModuleHost.cpp
)
add_library(HoroEngine::PackageLifecycle ALIAS HoroPackageLifecycle)
target_compile_features(HoroPackageLifecycle PUBLIC cxx_std_20)
target_link_libraries(HoroPackageLifecycle PUBLIC HoroEngine::Foundation HoroEngine::PackageActivationTypes HoroEngine::PackageSecurity
    HoroEngine::Extensions HoroEngine::AssetImporterCatalog)
target_link_libraries(HoroPackageLifecycle PRIVATE HoroPackageContentStagingInternal)

add_library(HoroNetworkTransportPackage STATIC application/network/NetworkTransportPackage.cpp)
add_library(HoroEngine::NetworkTransportPackage ALIAS HoroNetworkTransportPackage)
target_compile_features(HoroNetworkTransportPackage PUBLIC cxx_std_20)
target_link_libraries(HoroNetworkTransportPackage PUBLIC HoroEngine::NetworkTransportPolicy HoroEngine::PackageLifecycle)

add_library(HoroPackageGameplayHost STATIC packages/gameplay/GameplayPackageModuleHost.cpp)
add_library(HoroEngine::PackageGameplayHost ALIAS HoroPackageGameplayHost)
target_compile_features(HoroPackageGameplayHost PUBLIC cxx_std_20)
target_link_libraries(HoroPackageGameplayHost PUBLIC HoroEngine::PackageLifecycle HoroEngine::GameplayModuleHost HoroEngine::GameplayLua
    PRIVATE HoroPackageContentStagingInternal)

# Application coordination is shared; adapters depend on it, never the inverse.
include(application/packages/OperationContractsTargets.cmake)
add_library(HoroPackageApplication STATIC
        application/packages/PackageApplication.cpp
        application/packages/PackageApplicationProgress.cpp
        application/packages/PackageApplicationPlan.cpp
)
add_library(HoroEngine::PackageApplication ALIAS HoroPackageApplication)
target_compile_features(HoroPackageApplication PUBLIC cxx_std_20)
target_link_libraries(HoroPackageApplication PUBLIC HoroEngine::PackageLifecycle HoroEngine::PackageOperationContracts)

add_library(HoroCliNavigationAdapters STATIC cli/NavigationCommands.cpp)
add_library(HoroEngine::CliNavigationAdapters ALIAS HoroCliNavigationAdapters)
target_compile_features(HoroCliNavigationAdapters PUBLIC cxx_std_20)
target_link_libraries(HoroCliNavigationAdapters PUBLIC HoroEngine::CliHost HoroEngine::NavigationBakeAutomation)

add_library(HoroMcpNavigationAdapters STATIC mcp/NavigationTools.cpp)
add_library(HoroEngine::McpNavigationAdapters ALIAS HoroMcpNavigationAdapters)
target_compile_features(HoroMcpNavigationAdapters PUBLIC cxx_std_20)
target_link_libraries(HoroMcpNavigationAdapters PUBLIC HoroEngine::McpRegistry HoroEngine::NavigationBakeAutomation)

add_library(HoroMcpEditorCommandsInternal STATIC
    mcp/EditorCommandMcpSession.cpp mcp/EditorMcpWorkspaceHost.cpp mcp/EditorSourceMcpTools.cpp mcp/EditorOperationMcpTools.cpp
    mcp/EditorInspectionMcpTools.cpp mcp/EditorDebugCaptureMcpTools.cpp mcp/EditorViewportMcpTools.cpp)
target_compile_features(HoroMcpEditorCommandsInternal PUBLIC cxx_std_20)
set(_horo_mcp_editor_command_headers "${CMAKE_CURRENT_BINARY_DIR}/mcp_editor_command_headers")
foreach(command IN ITEMS Source Build Test Inspection)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/mcp/Editor${command}McpTools.h"
        "${_horo_mcp_editor_command_headers}/Editor${command}McpTools.h")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/screens/workspace/commands/Editor${command}CommandEndpoint.h"
        "${_horo_mcp_editor_command_headers}/Editor${command}CommandEndpoint.h")
endforeach ()
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/mcp/EditorCommandMcpSession.h"
    "${_horo_mcp_editor_command_headers}/EditorCommandMcpSession.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/mcp/EditorDebugCaptureMcpTools.h"
    "${_horo_mcp_editor_command_headers}/EditorDebugCaptureMcpTools.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/screens/workspace/inspection/EditorDebugCapture.h"
    "${_horo_mcp_editor_command_headers}/EditorDebugCapture.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/EditorViewportImageCapture.h"
    "${_horo_mcp_editor_command_headers}/editor/renderer/EditorViewportImageCapture.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/mcp/EditorMcpWorkspaceHost.h"
    "${_horo_mcp_editor_command_headers}/EditorMcpWorkspaceHost.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/screens/workspace/commands/EditorWorkspaceCommandAccess.h"
    "${_horo_mcp_editor_command_headers}/EditorWorkspaceCommandAccess.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/screens/workspace/commands/EditorInspectionMath.h"
    "${_horo_mcp_editor_command_headers}/EditorInspectionMath.h")
target_include_directories(HoroMcpEditorCommandsInternal PUBLIC "$<BUILD_INTERFACE:${_horo_mcp_editor_command_headers}>")
target_link_libraries(HoroMcpEditorCommandsInternal
    PUBLIC HoroEngine::McpRegistry HoroEngine::WorkspaceCommandContracts HoroEngine::GameplayBuildContracts
    PRIVATE HoroEngine::McpController)

add_library(HoroCliPackageAdapters STATIC cli/PackageCommands.cpp)
add_library(HoroEngine::CliPackageAdapters ALIAS HoroCliPackageAdapters)
target_compile_features(HoroCliPackageAdapters PUBLIC cxx_std_20)
target_link_libraries(HoroCliPackageAdapters PUBLIC HoroEngine::CliHost HoroEngine::PackageApplication)

add_library(HoroMcpPackageAdapters STATIC mcp/PackageTools.cpp)
add_library(HoroEngine::McpPackageAdapters ALIAS HoroMcpPackageAdapters)
target_compile_features(HoroMcpPackageAdapters PUBLIC cxx_std_20)
target_link_libraries(HoroMcpPackageAdapters PUBLIC HoroEngine::McpRegistry HoroEngine::PackageApplication)

include(editor/modals/packages/Targets.cmake)
if (HORO_BUILD_EDITOR_GUI)
    include(editor/modals/packages/PresentationTargets.cmake)
    target_link_libraries(HoroGui PUBLIC HoroEngine::PackageOperationContracts PRIVATE HoroEditorPackageModalInternal)
endif ()

# Host-side bridge: sequence model and runtime remain independent of Extensions.
add_library(HoroGameplayAiScriptBridge STATIC
    gameplay/GameplayAiScriptBridge.cpp
    gameplay/GameplayAiScriptDescriptor.cpp
    gameplay/GameplayAiScriptValue.cpp)
add_library(HoroEngine::GameplayAiScriptBridge ALIAS HoroGameplayAiScriptBridge)
target_compile_features(HoroGameplayAiScriptBridge PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayAiScriptBridge PUBLIC HoroEngine::GameplayAiIntegration HoroEngine::Extensions)

add_library(HoroCinematicScriptBridge STATIC
        runtime/cinematic/script/ScriptEventCook.cpp
        runtime/cinematic/script/GameplayEventAdapter.cpp
)
add_library(HoroEngine::CinematicScriptBridge ALIAS HoroCinematicScriptBridge)
target_compile_features(HoroCinematicScriptBridge PUBLIC cxx_std_20)
target_link_libraries(HoroCinematicScriptBridge PUBLIC HoroEngine::CinematicRuntime HoroEngine::Extensions HoroEngine::GameplayModuleHost)

# Host composition bridge: neither Platform Services nor Extensions depends on the other.
add_library(HoroPlatformServicesExtension STATIC
        platform_services/PlatformProviderAdmission.cpp
        platform_services/PlatformProviderLifecycleDispatch.cpp
        platform_services/PlatformProviderLifecycleHost.cpp)
add_library(HoroEngine::PlatformServicesExtension ALIAS HoroPlatformServicesExtension)
target_compile_features(HoroPlatformServicesExtension PUBLIC cxx_std_20)
target_link_libraries(HoroPlatformServicesExtension PUBLIC HoroEngine::PlatformServices HoroEngine::Extensions)

if (HORO_BUILD_EDITOR_GUI)
    target_link_libraries(HoroGui PUBLIC HoroEngine::Extensions)
endif ()

# Apply the build-tree public/private include contract only after every optional
# production target has been declared.
# Deliberate app/test composition seam for built-in, headless asset capabilities.
set(HORO_BUILTIN_COOKER_HOST_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/internal/builtin-cookers")
file(MAKE_DIRECTORY "${HORO_BUILTIN_COOKER_HOST_HEADERS}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/runtime/assets/cooker/builtin/HeadlessMeshCooker.h" "${HORO_BUILTIN_COOKER_HOST_HEADERS}/HeadlessMeshCooker.h")
add_library(HoroBuiltinAssetCookerHostInternal INTERFACE)
target_include_directories(HoroBuiltinAssetCookerHostInternal INTERFACE "${HORO_BUILTIN_COOKER_HOST_HEADERS}")
target_link_libraries(HoroBuiltinAssetCookerHostInternal INTERFACE HoroEngine::AssetCore)

add_library(HoroPrefabCookHost STATIC
        application/assets/SequenceCooker.cpp
        application/assets/UiDocumentCooker.cpp
        application/assets/PrefabCookSchemaContext.cpp
        application/assets/PrefabCookSemanticInputs.cpp
        application/assets/PrefabSceneCookHost.cpp
        application/assets/PrefabReleaseContent.cpp
        application/assets/PrefabSceneCookCapture.cpp
        application/assets/PrefabSceneCookCatalog.cpp
        application/assets/PrefabTemplateCookCatalog.cpp
        application/assets/PrefabSceneCookState.h)
add_library(HoroEngine::PrefabCookHost ALIAS HoroPrefabCookHost)
target_compile_features(HoroPrefabCookHost PUBLIC cxx_std_20)
target_link_libraries(HoroPrefabCookHost PRIVATE HoroEngine::PrefabProjectSettings HoroEngine::ProjectAiSettings)
target_link_libraries(HoroPrefabCookHost PRIVATE HoroEngine::AnimationAssetCook HoroUiCanvasSourceHostInternal HoroEngine::CinematicSequenceAsset)
target_link_libraries(HoroPrefabCookHost
        PUBLIC HoroEngine::ProjectCompatibility HoroEngine::ReleaseBuild HoroEngine::AssetCore HoroEngine::ProjectMigrations
               HoroPackageSecurity HoroEngine::PrefabAuthoring HoroEngine::SceneCook HoroEngine::SceneRuntimeConversion
        PRIVATE nlohmann_json::nlohmann_json)

include(application/assets/ProjectPhysicsCaptureTargets.cmake)

# The offline cook host consumes portable project evidence.
add_library(HoroPhysicsTriggerVolumeHost STATIC application/assets/PhysicsTriggerVolumeHost.cpp)
add_library(HoroEngine::PhysicsTriggerVolumeHost ALIAS HoroPhysicsTriggerVolumeHost)
target_compile_features(HoroPhysicsTriggerVolumeHost PUBLIC cxx_std_20)
target_link_libraries(HoroPhysicsTriggerVolumeHost PUBLIC HoroEngine::ProjectPhysicsCapture HoroEngine::PrefabCookHost)

# Explicit Assets/RuntimeUi tooling bridge; generic Application has no reverse Runtime dependency.
add_library(HoroUiStyleWorkspaceApplication STATIC
        application/ui/UiStyleCook.cpp
        application/ui/UiStyleWorkspace.cpp
        application/ui/UiStyleWorkspaceCapture.cpp
        application/ui/UiStyleWorkspaceLoad.cpp
        application/ui/UiStyleWorkspaceProducer.cpp)
add_library(HoroEngine::UiStyleWorkspaceApplication ALIAS HoroUiStyleWorkspaceApplication)
target_compile_features(HoroUiStyleWorkspaceApplication PUBLIC cxx_std_20)
target_link_libraries(HoroUiStyleWorkspaceApplication
        PUBLIC HoroEngine::RuntimeUiCore HoroEngine::AssetCore
        PRIVATE HoroEngine::AssetCatalog)

# General module bindings compose the neutral authority with two concrete VMs.
include(HoroScriptModuleRuntime)
horo_add_script_module_runtime_targets()
if(TARGET HoroGui)
    target_sources(HoroGui PRIVATE editor/screens/workspace/gameplay/EditorWorkspaceControllerModuleScripts.cpp)
    target_link_libraries(HoroGui PRIVATE HoroScriptModuleHostInternal)
endif()

include(HoroPublicHeaderOwnership)

if(TARGET HoroEditorViewportMetal)
    target_link_libraries(HoroEditorViewportMetal PUBLIC HoroEditorViewportShaderRecipeInternal
        PRIVATE HoroRenderFrontendResourceAccessInternal HoroEditorViewportColorInternal)
endif()
foreach(color_consumer HoroGui HoroEditorViewportMetal HoroEditorViewportOpenGL HoroEditorVulkanGuiInternal)
    if(TARGET ${color_consumer})
        target_link_libraries(${color_consumer} PUBLIC HoroEditorViewportColorContractInternal)
    endif()
endforeach()
if(TARGET HoroEditorViewportOpenGL)
    set(_horo_gl_validation_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/opengl-program-validation")
    file(MAKE_DIRECTORY "${_horo_gl_validation_headers}")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/modules/opengl/OpenGLProgramValidation.h"
        "${_horo_gl_validation_headers}/OpenGLProgramValidation.h")
    add_library(HoroRenderOpenGLProgramValidationInternal INTERFACE)
    target_include_directories(HoroRenderOpenGLProgramValidationInternal INTERFACE "${_horo_gl_validation_headers}")
    target_link_libraries(HoroRenderOpenGLProgramValidationInternal INTERFACE HoroEngine::RenderOpenGL)
    target_link_libraries(HoroEditorViewportOpenGL PUBLIC HoroEditorViewportShaderRecipeInternal
        PRIVATE HoroRenderFrontendResourceAccessInternal HoroRenderOpenGLProgramValidationInternal)
endif()

if(TARGET HoroEditorVulkanShaderInternal)
    target_link_libraries(HoroEditorVulkanShaderInternal PRIVATE HoroEditorViewportShaderRecipeInternal)
endif()
if(TARGET HoroEditorVulkanGuiInternal)
    target_link_libraries(HoroEditorVulkanGuiInternal PRIVATE HoroEditorViewportShaderRecipeInternal)
endif()

foreach(HORO_LIGHTING_CONSUMER IN ITEMS HoroEditorViewportOpenGL HoroEditorViewportMetal HoroEditorVulkanGuiInternal)
    if(TARGET ${HORO_LIGHTING_CONSUMER})
        # Viewport renderer declarations expose the narrow lighting types to their consumers.
        target_link_libraries(${HORO_LIGHTING_CONSUMER} PUBLIC HoroEngine::EditorViewportLightingInternal)
    endif()
endforeach()

include("${PROJECT_SOURCE_DIR}/cmake/physics/HoroPhysicsState.cmake")
