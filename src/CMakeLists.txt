include("${PROJECT_SOURCE_DIR}/cmake/HoroCoreSourceSets.cmake")

add_library(HoroSceneIdentity INTERFACE)
add_library(HoroEngine::SceneIdentity ALIAS HoroSceneIdentity)
target_compile_features(HoroSceneIdentity INTERFACE cxx_std_20)

add_library(HoroFoundation STATIC ${HORO_FOUNDATION_SOURCES})

add_library(HoroEngine::Foundation ALIAS HoroFoundation)

add_library(HoroCaptionTransport INTERFACE)
add_library(HoroEngine::CaptionTransport ALIAS HoroCaptionTransport)
target_compile_features(HoroCaptionTransport INTERFACE cxx_std_20)

add_library(HoroVisualAccessibility STATIC
        runtime/accessibility/VisualAccessibility.cpp
        runtime/accessibility/VisualAccessibilitySettings.cpp
        runtime/accessibility/VisualSafetySettings.cpp
        runtime/accessibility/Contrast.cpp
)
add_library(HoroEngine::VisualAccessibility ALIAS HoroVisualAccessibility)
target_compile_features(HoroVisualAccessibility PUBLIC cxx_std_20)
target_link_libraries(HoroVisualAccessibility PUBLIC HoroEngine::Foundation)

add_library(HoroGameplayAccessibility STATIC gameplay/accessibility/GameplayAccessibility.cpp)
add_library(HoroEngine::GameplayAccessibility ALIAS HoroGameplayAccessibility)
target_compile_features(HoroGameplayAccessibility PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayAccessibility PUBLIC HoroEngine::Foundation HoroEngine::GameplayApi)

# Optional adapter boundary; the baseline Platform target acquires no UI dependency.
add_library(HoroPlatformAccessibility STATIC platform/NullAccessibilityBridge.cpp platform/AccessibilitySettings.cpp)
add_library(HoroEngine::PlatformAccessibility ALIAS HoroPlatformAccessibility)
target_compile_features(HoroPlatformAccessibility PUBLIC cxx_std_20)
target_link_libraries(HoroPlatformAccessibility PUBLIC HoroEngine::Foundation HoroEngine::RuntimeUi)
add_subdirectory(runtime/console)

target_compile_features(HoroFoundation PUBLIC cxx_std_20)
target_compile_definitions(HoroFoundation PUBLIC HORO_ENABLE_TELEMETRY=$<BOOL:${HORO_ENABLE_TELEMETRY}>)
target_include_directories(HoroFoundation
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
        PRIVATE
        $<TARGET_PROPERTY:nlohmann_json::nlohmann_json,INTERFACE_INCLUDE_DIRECTORIES>
)

# The native owner implements only this staged, non-installed lease-state contract.
add_library(HoroPublicationLockInternal INTERFACE)
set(_horo_publication_lock_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/publication-lock")
file(MAKE_DIRECTORY "${_horo_publication_lock_headers}")
configure_file(foundation/PublicationLockState.h
        "${_horo_publication_lock_headers}/PublicationLockState.h" COPYONLY)
target_include_directories(HoroPublicationLockInternal INTERFACE "${_horo_publication_lock_headers}")
target_include_directories(HoroFoundation PRIVATE
        "$<TARGET_PROPERTY:HoroPublicationLockInternal,INTERFACE_INCLUDE_DIRECTORIES>")
add_library(HoroHostErrors STATIC hosts/ErrorTranslation.cpp)
add_library(HoroEngine::HostErrors ALIAS HoroHostErrors)
target_compile_features(HoroHostErrors PUBLIC cxx_std_20)
target_link_libraries(HoroHostErrors PUBLIC HoroEngine::Foundation PRIVATE nlohmann_json::nlohmann_json)

# Data-only detached envelope ownership; importing it never links verification or crypto providers.
add_library(HoroSecurityEnvelope INTERFACE)
add_library(HoroEngine::SecurityEnvelope ALIAS HoroSecurityEnvelope)
target_compile_features(HoroSecurityEnvelope INTERFACE cxx_std_20)
target_link_libraries(HoroSecurityEnvelope INTERFACE HoroEngine::Foundation)

add_library(HoroSecurity STATIC
        security/AgentPolicy.cpp
        security/SecurityErrors.cpp
        security/SecureMemory.cpp
        security/CredentialStore.cpp
        security/ArtifactSignature.cpp
        security/MbedTlsSignatureProvider.cpp
)
add_library(HoroEngine::Security ALIAS HoroSecurity)
target_compile_features(HoroSecurity PUBLIC cxx_std_20)
target_link_libraries(HoroSecurity PUBLIC HoroEngine::Foundation HoroEngine::SecurityEnvelope PRIVATE MbedTLS::mbedcrypto)

add_library(HoroCliHost STATIC
        cli/CliCommandRegistry.cpp
        cli/CliCommandHelp.cpp
        cli/CliCommonOptions.cpp
        cli/CliDispatcher.cpp
        cli/CliExecutionLifecycle.cpp
        cli/CliErrors.cpp
        cli/CliOptionParser.cpp
        cli/CliInputValidation.cpp
        cli/CliOutputPresenter.cpp
)
add_library(HoroEngine::CliHost ALIAS HoroCliHost)
target_compile_features(HoroCliHost PUBLIC cxx_std_20)
target_link_libraries(HoroCliHost
        PUBLIC HoroEngine::Foundation HoroEngine::HostErrors
        PRIVATE nlohmann_json::nlohmann_json
)

add_library(HoroMcpSession STATIC
        mcp/McpAuditTelemetry.cpp
        mcp/McpAuthorization.cpp
        mcp/McpErrors.cpp
        mcp/McpJsonBounds.cpp
        mcp/McpSession.cpp
        mcp/McpInProcessAdapter.cpp
        mcp/McpLocalTransport.cpp
)
add_library(HoroEngine::McpSession ALIAS HoroMcpSession)
target_compile_features(HoroMcpSession PUBLIC cxx_std_20)
target_link_libraries(HoroMcpSession PUBLIC HoroEngine::Foundation HoroEngine::Security nlohmann_json::nlohmann_json)

add_library(HoroMcpRegistry STATIC mcp/McpToolRegistry.cpp)
add_library(HoroEngine::McpRegistry ALIAS HoroMcpRegistry)
target_compile_features(HoroMcpRegistry PUBLIC cxx_std_20)
target_link_libraries(HoroMcpRegistry PUBLIC HoroEngine::McpSession)

add_library(HoroMcpController STATIC mcp/McpController.cpp)
add_library(HoroEngine::McpController ALIAS HoroMcpController)
target_compile_features(HoroMcpController PUBLIC cxx_std_20)
target_link_libraries(HoroMcpController PUBLIC HoroEngine::McpRegistry)

add_library(HoroProjectReadFilesApi STATIC platform/code_query/ProjectReadFiles.cpp)
add_library(HoroEngine::ProjectReadFilesApi ALIAS HoroProjectReadFilesApi)
target_compile_features(HoroProjectReadFilesApi PUBLIC cxx_std_20)
target_link_libraries(HoroProjectReadFilesApi PUBLIC HoroEngine::Foundation)

add_library(HoroPlatformProjectReadFiles STATIC
    platform/code_query/NativeProjectReadFiles.cpp
    platform/code_query/ProjectReadNativeHandle.cpp)
add_library(HoroEngine::PlatformProjectReadFiles ALIAS HoroPlatformProjectReadFiles)
target_compile_features(HoroPlatformProjectReadFiles PUBLIC cxx_std_20)
target_link_libraries(HoroPlatformProjectReadFiles PUBLIC HoroEngine::ProjectReadFilesApi)
if (WIN32)
    target_sources(HoroPlatformProjectReadFiles PRIVATE platform/code_query/ProjectReadNativeWindows.cpp)
    target_compile_definitions(HoroPlatformProjectReadFiles PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
else ()
    target_sources(HoroPlatformProjectReadFiles PRIVATE platform/code_query/ProjectReadNativePosix.cpp)
endif ()

# Only this existing root-handle contract is shared with the immutable-storage backend.
add_library(HoroRootedFileNativeInternal INTERFACE)
set(_horo_rooted_file_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/rooted-file")
file(MAKE_DIRECTORY "${_horo_rooted_file_headers}")
configure_file(platform/code_query/ProjectReadNative.h
    "${_horo_rooted_file_headers}/ProjectReadNative.h" COPYONLY)
target_include_directories(HoroRootedFileNativeInternal INTERFACE "${_horo_rooted_file_headers}")

# Native composition builders share handles through a narrow, non-installed contract only.
add_library(HoroRootedProjectOwnersInternal INTERFACE)
set(_horo_project_owner_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/project-owners")
file(MAKE_DIRECTORY "${_horo_project_owner_headers}")
configure_file(platform/RootedProjectOwnersInternal.h
    "${_horo_project_owner_headers}/RootedProjectOwnersInternal.h" COPYONLY)
target_include_directories(HoroRootedProjectOwnersInternal INTERFACE "${_horo_project_owner_headers}")
target_link_libraries(HoroRootedProjectOwnersInternal INTERFACE HoroEngine::ProjectReadFilesApi HoroRootedFileNativeInternal)
target_link_libraries(HoroPlatformProjectReadFiles PRIVATE HoroRootedProjectOwnersInternal)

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

# Both concrete storage capabilities share only these non-installed root-relative native primitives.
add_library(HoroRootedStorageNativeInternal STATIC)
set(_horo_rooted_storage_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/rooted-storage")
file(MAKE_DIRECTORY "${_horo_rooted_storage_headers}")
configure_file(platform/file_storage/ImmutableFileNative.h
    "${_horo_rooted_storage_headers}/ImmutableFileNative.h" COPYONLY)
target_include_directories(HoroRootedStorageNativeInternal PUBLIC "${_horo_rooted_storage_headers}")
target_link_libraries(HoroRootedStorageNativeInternal PUBLIC HoroEngine::PlatformProjectReadFiles HoroRootedFileNativeInternal)
target_compile_features(HoroRootedStorageNativeInternal PUBLIC cxx_std_20)
if (WIN32)
    target_sources(HoroRootedStorageNativeInternal PRIVATE platform/file_storage/ImmutableFileNativeWindows.cpp)
    target_compile_definitions(HoroRootedStorageNativeInternal PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
else ()
    target_sources(HoroRootedStorageNativeInternal PRIVATE platform/file_storage/ImmutableFileNativePosix.cpp)
endif ()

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

add_library(HoroSourceDocumentCodeQuery STATIC editor/services/SourceDocumentCodeQuery.cpp)
add_library(HoroEngine::SourceDocumentCodeQuery ALIAS HoroSourceDocumentCodeQuery)
target_compile_features(HoroSourceDocumentCodeQuery PUBLIC cxx_std_20)
target_link_libraries(HoroSourceDocumentCodeQuery PUBLIC HoroEngine::EditorServices HoroEngine::ProjectCodeQuery)

# Non-installed, deliberately narrow native race-test contract. No repository-wide src visibility.
if (BUILD_TESTING)
    add_library(HoroProjectReadFilesTestingInternal INTERFACE)
    set(_horo_read_test_headers "${CMAKE_CURRENT_BINARY_DIR}/project_read_testing")
    file(MAKE_DIRECTORY "${_horo_read_test_headers}")
    configure_file(platform/code_query/ProjectCodeFilesTesting.h
        "${_horo_read_test_headers}/ProjectCodeFilesTesting.h" COPYONLY)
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
configure_file(editor/agent/AgentTurn.h "${_horo_agent_turn_headers}/AgentTurn.h" COPYONLY)
configure_file(editor/agent/AgentContext.h "${_horo_agent_turn_headers}/AgentContext.h" COPYONLY)
configure_file(editor/agent/AgentBackgroundTurn.h "${_horo_agent_turn_headers}/AgentBackgroundTurn.h" COPYONLY)
target_include_directories(HoroEditorAgentTurnInternal INTERFACE "${_horo_agent_turn_headers}")
target_link_libraries(HoroEditorAgentTurnInternal PUBLIC HoroEngine::ModelProvider HoroEngine::ProjectCodeQuery HoroEngine::Security)

if(HORO_BUILD_EDITOR_GUI OR BUILD_TESTING)
    add_library(HoroEditorAgentHistoryInternal STATIC
        editor/agent/AgentConversationStore.cpp editor/agent/AgentHistorySession.cpp editor/agent/AgentHistoryReview.cpp)
    target_compile_features(HoroEditorAgentHistoryInternal PUBLIC cxx_std_20)
    set(_horo_agent_history_headers "${CMAKE_CURRENT_BINARY_DIR}/editor_agent_history_headers")
    file(MAKE_DIRECTORY "${_horo_agent_history_headers}")
    configure_file(editor/agent/AgentConversationStore.h "${_horo_agent_history_headers}/AgentConversationStore.h" COPYONLY)
    configure_file(editor/agent/AgentHistorySession.h "${_horo_agent_history_headers}/AgentHistorySession.h" COPYONLY)
    configure_file(editor/agent/AgentHistoryReview.h "${_horo_agent_history_headers}/AgentHistoryReview.h" COPYONLY)
    target_include_directories(HoroEditorAgentHistoryInternal INTERFACE "${_horo_agent_history_headers}")
    target_link_libraries(HoroEditorAgentHistoryInternal
        PUBLIC HoroEngine::Foundation HoroEngine::Security
        PRIVATE HoroEngine::Assets HoroThirdParty::SQLite nlohmann_json::nlohmann_json)
endif()

add_library(HoroMcpEditorAgentToolsInternal STATIC editor/agent/AgentTurnMcp.cpp editor/agent/AgentLocalSceneTurn.cpp
    editor/agent/AgentLocalDiagnostics.cpp)
target_compile_features(HoroMcpEditorAgentToolsInternal PUBLIC cxx_std_20)
configure_file(editor/agent/AgentTurnMcp.h "${_horo_agent_turn_headers}/AgentTurnMcp.h" COPYONLY)
configure_file(editor/agent/AgentLocalSceneTurn.h "${_horo_agent_turn_headers}/AgentLocalSceneTurn.h" COPYONLY)
target_include_directories(HoroMcpEditorAgentToolsInternal INTERFACE "${_horo_agent_turn_headers}")
target_link_libraries(HoroMcpEditorAgentToolsInternal
    PUBLIC HoroEditorAgentTurnInternal HoroEngine::McpSession
    PRIVATE HoroEngine::McpController HoroEngine::McpProjectCodeQuery HoroEngine::ModelProviderAdapters)

add_library(HoroModelProviderAdapters STATIC editor/agent/ReferenceModelProviders.cpp editor/agent/ReferenceModelStream.cpp)
add_library(HoroEngine::ModelProviderAdapters ALIAS HoroModelProviderAdapters)
target_compile_features(HoroModelProviderAdapters PUBLIC cxx_std_20)
target_link_libraries(HoroModelProviderAdapters
        PUBLIC HoroEngine::ModelProvider
        PRIVATE HoroEngine::Security nlohmann_json::nlohmann_json CURL::libcurl)

set(HORO_PLATFORM_FILE_API_PATH_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/platform_file_api_path_headers")
file(MAKE_DIRECTORY "${HORO_PLATFORM_FILE_API_PATH_HEADERS}")
file(GENERATE OUTPUT "${HORO_PLATFORM_FILE_API_PATH_HEADERS}/NativeFileApiPath.h"
        CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/platform/NativeFileApiPath.h\"\n")
add_library(HoroPlatformFileApiPathInternal INTERFACE)
target_compile_features(HoroPlatformFileApiPathInternal INTERFACE cxx_std_20)
target_include_directories(HoroPlatformFileApiPathInternal INTERFACE "${HORO_PLATFORM_FILE_API_PATH_HEADERS}")

add_library(HoroPlatform STATIC
        platform/Platform.cpp
        platform/PlatformRead.cpp
        platform/NativeFileSystemErrors.cpp
        platform/PlatformPublicationLock.cpp
        platform/ProductProbeLease.cpp
        platform/PlatformErrors.cpp
        platform/ConfigurationFileStore.cpp
        platform/file_storage/NativePublicationFileSystem.cpp
        platform/android/AndroidLifecycle.cpp
        platform/android/AndroidLifecycleAdapter.cpp
        platform/android/AndroidStorage.cpp
)

if (WIN32)
    target_sources(HoroPlatform PRIVATE
            platform/file_storage/PublicationFileNativeWindows.cpp
            platform/windows/DynamicLibrary_Windows.cpp
            platform/windows/ExternalProcess_Windows.cpp
            platform/windows/NativeCredentialBackend_Windows.cpp
            platform/windows/SecureRandom_Windows.cpp)
    target_compile_definitions(HoroPlatform PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    target_link_libraries(HoroPlatform PRIVATE advapi32 bcrypt)
else ()
    target_sources(HoroPlatform PRIVATE
            platform/file_storage/PublicationFileNativePosix.cpp
            platform/posix/DynamicLibrary_Posix.cpp
            platform/posix/ExternalProcess_Posix.cpp
            platform/posix/SecureRandom_Posix.cpp)
    target_link_libraries(HoroPlatform PRIVATE dl)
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
target_link_libraries(HoroPlatform PRIVATE HoroRootedProjectOwnersInternal)

target_compile_features(HoroPlatform PUBLIC cxx_std_20)
target_include_directories(HoroPlatform
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(HoroPlatform PUBLIC HoroEngine::Foundation HoroEngine::Security)
target_link_libraries(HoroPlatform PRIVATE HoroRootedStorageNativeInternal)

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
target_include_directories(HoroPlatform PRIVATE
        "$<TARGET_PROPERTY:HoroPublicationLockInternal,INTERFACE_INCLUDE_DIRECTORIES>")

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
target_link_libraries(HoroPlatformServicesAuthoring PUBLIC HoroEngine::PlatformServices HoroEngine::Application HoroEngine::Assets PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroProgressionApplication STATIC application/ProgressionUseCases.cpp)
add_library(HoroEngine::ProgressionApplication ALIAS HoroProgressionApplication)
target_compile_features(HoroProgressionApplication PUBLIC cxx_std_20)
target_link_libraries(HoroProgressionApplication PUBLIC HoroEngine::PlatformServices)

add_library(HoroPackages STATIC
        packages/cache/PackageCache.cpp
        packages/cache/PackageCachePublisherEnvelope.cpp
        packages/resolver/PackageDependencyResolver.cpp
        packages/resolver/PackageLockfile.cpp
        packages/resolver/PackageMigration.cpp
        packages/resolver/PackageRequest.cpp
        packages/validation/PackagePath.cpp
        packages/validation/PackageArchive.cpp
        packages/validation/PackageFileManifest.cpp
        packages/validation/PackageValidationDetail.cpp
)
add_library(HoroEngine::Packages ALIAS HoroPackages)
target_compile_features(HoroPackages PUBLIC cxx_std_20)
target_link_libraries(HoroPackages PUBLIC HoroEngine::Foundation HoroEngine::SecurityEnvelope PRIVATE utf8proc nlohmann_json::nlohmann_json miniz)

add_library(HoroPackageSecurity STATIC
        packages/restore/GameplaySourceLibrary.cpp
        packages/restore/PackageInstall.cpp
        packages/restore/PackageInstallErrors.cpp
        packages/restore/PackageRestore.cpp
        packages/restore/PackageRestoreService.cpp
        packages/restore/PackageRestoreErrors.cpp
        packages/verification/PackagePublisherVerification.cpp
        packages/verification/PackagePublisherVerificationErrors.cpp
)
add_library(HoroEngine::PackageSecurity ALIAS HoroPackageSecurity)
target_compile_features(HoroPackageSecurity PUBLIC cxx_std_20)
target_link_libraries(HoroPackageSecurity PUBLIC HoroEngine::Foundation HoroPackages HoroEngine::Security PRIVATE nlohmann_json::nlohmann_json)

include(HoroPrefabPersistence)
horo_add_project_version_target()

add_library(HoroApplication STATIC
        application/observability/HostObservability.cpp
        application/project/ProjectErrors.cpp
        application/project/ProjectCompatibility.cpp
        application/project_migration/ProjectMigrationRegistry.cpp
        application/project_migration/ProjectMigrationExecution.cpp
        application/release/DistributionModel.cpp
        application/release/ReleaseArtifactManifest.cpp
        application/release/ReleaseCandidateVerification.cpp
        application/release/ReleaseArtifactVerification.cpp
        application/release/ReleaseChecksums.cpp
        application/release/ReleaseBuildProvenance.cpp
        application/release/ReleaseBuildProvenanceCapture.cpp
        application/release/ReleaseErrors.cpp
        application/release/ReleaseJobTracker.cpp
        application/release/ReleasePipelineExecutor.cpp
        application/release/ReleasePackageProducer.cpp
        application/release/ReleasePublication.cpp
        application/release/ReleaseSigningBoundary.cpp
        application/release/ReleaseProfile.cpp
        application/release/ReleasePreflight.cpp
        application/release/ReleaseTargetMatrix.cpp
        application/release/ReleaseVersion.cpp
)
add_library(HoroEngine::Application ALIAS HoroApplication)
target_compile_features(HoroApplication PUBLIC cxx_std_20)
target_include_directories(HoroApplication
        PUBLIC ${PROJECT_SOURCE_DIR}/include
        PRIVATE ${HORO_GENERATED_DIR}
)
target_link_libraries(HoroApplication PUBLIC HoroEngine::ProjectVersion)
target_link_libraries(HoroApplication
        PUBLIC HoroEngine::Foundation
        PRIVATE HoroEngine::Security nlohmann_json::nlohmann_json
)
add_dependencies(HoroApplication HoroProjectCompatibilityCatalog)

add_library(HoroSaveCloudTransport STATIC
        application/cloud_save/CloudSaveMutationJournal.cpp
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
target_link_libraries(HoroReleaseProcess PUBLIC HoroEngine::Application HoroEngine::Platform)

add_library(HoroReleaseService STATIC application/release/ReleaseService.cpp application/release/ReleaseRunHistory.cpp)
add_library(HoroEngine::ReleaseService ALIAS HoroReleaseService)
target_compile_features(HoroReleaseService PUBLIC cxx_std_20)
target_link_libraries(HoroReleaseService PUBLIC HoroEngine::Application HoroEngine::Foundation PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroReleaseGitHub STATIC application/release/GitHubReleasePublication.cpp)
add_library(HoroEngine::ReleaseGitHub ALIAS HoroReleaseGitHub)
target_compile_features(HoroReleaseGitHub PUBLIC cxx_std_20)
target_link_libraries(HoroReleaseGitHub PUBLIC HoroEngine::Application PRIVATE nlohmann_json::nlohmann_json)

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
target_link_libraries(HoroUpdateManifest PUBLIC HoroEngine::Application HoroEngine::Security PRIVATE nlohmann_json::nlohmann_json)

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
target_link_libraries(HoroUpdateDownload PUBLIC HoroEngine::UpdateTransfer HoroEngine::Platform PRIVATE CURL::libcurl miniz)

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
        ${HORO_PROJECT_MIGRATION_CATALOG_CPP}
        ${HORO_PROJECT_MIGRATION_SOURCES}
)
add_library(HoroEngine::ProjectMigrations ALIAS HoroProjectMigrations)
target_compile_features(HoroProjectMigrations PUBLIC cxx_std_20)
target_include_directories(HoroProjectMigrations
        PUBLIC ${PROJECT_SOURCE_DIR}/include
        PRIVATE ${PROJECT_SOURCE_DIR} ${HORO_GENERATED_DIR}
)
target_link_libraries(HoroProjectMigrations PUBLIC HoroEngine::Application
        PRIVATE HoroEngine::ProjectSettings HoroEngine::ProjectSurfaceSettings HoroEngine::NavigationApi HoroEngine::Assets HoroEngine::PlatformServicesAuthoring nlohmann_json::nlohmann_json)
add_dependencies(HoroProjectMigrations HoroProjectMigrationCatalog)

add_library(HoroProjectSettings STATIC application/project/ProjectNetworkSettings.cpp
        application/project/ProjectAiSettings.cpp
        application/project/NavigationProjectSettingsStore.cpp
        application/project/NavigationProjectSettings.cpp
        application/project/NavigationProjectSettingsCodec.cpp)
add_library(HoroEngine::ProjectSettings ALIAS HoroProjectSettings)
target_compile_features(HoroProjectSettings PUBLIC cxx_std_20)
target_link_libraries(HoroProjectSettings PRIVATE nlohmann_json::nlohmann_json)
target_link_libraries(HoroProjectSettings PUBLIC HoroEngine::Application HoroEngine::NetworkApi HoroEngine::NavigationApi HoroEngine::Assets HoroEngine::AI)

add_library(HoroSaveApi STATIC
        runtime/save/SaveErrors.cpp
        runtime/save/SaveIdentity.cpp
        runtime/save/SaveParticipantRegistry.cpp
        runtime/save/SaveRestoreReferenceContext.cpp
)
add_library(HoroEngine::SaveApi ALIAS HoroSaveApi)
target_compile_features(HoroSaveApi PUBLIC cxx_std_20)
target_link_libraries(HoroSaveApi PUBLIC HoroEngine::Foundation)

# Shared non-installed checked duration arithmetic; no host or UI authority crosses this boundary.
add_library(HoroRationalDurationInternal INTERFACE)
target_include_directories(HoroRationalDurationInternal INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/foundation/time/internal>)
target_link_libraries(HoroRationalDurationInternal INTERFACE HoroEngine::Foundation)

# Non-installed, owner-scoped presentation baseline qualification; no repository-wide includes.
add_library(HoroRuntimeFrameInternal INTERFACE)
target_include_directories(HoroRuntimeFrameInternal INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/frame/internal>)
target_link_libraries(HoroRuntimeFrameInternal INTERFACE HoroEngine::Foundation)

add_library(HoroRuntime STATIC
        runtime/frame/FrameScheduler.cpp
        runtime/frame/FrameSchedulerDispatch.cpp
        runtime/frame/RuntimeDispatchEvidence.cpp
        runtime/frame/RuntimeSimulationLeases.cpp
        runtime/frame/RuntimeSimulationControl.cpp
        runtime/frame/RuntimeSimulationCutoff.cpp
        runtime/frame/RuntimeSimulationAccumulator.cpp
        runtime/lifecycle/RuntimeLifecycle.cpp
        runtime/lifecycle/RuntimeHost.cpp
        runtime/lifecycle/RuntimeErrors.cpp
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
        runtime/save/SaveNamespace.cpp
        runtime/save/SaveParticipation.cpp
        runtime/save/SaveCaptureSnapshot.cpp
        runtime/save/RuntimeSaveSession.cpp
        runtime/save/RuntimeSaveSessionHandoff.cpp
        runtime/save/SaveRestoreTransaction.cpp
        runtime/save/SaveGameplayCheckpoint.cpp
        runtime/save/SaveRestoreTransactionReferences.cpp
        runtime/save/SaveArchiveMetadata.cpp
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
        runtime/save/SaveSceneCanonicalPreservation.cpp
        runtime/save/SaveArchiveFraming.cpp
        runtime/save/SaveArchiveReader.cpp
        runtime/save/SaveArchiveReaderEnvelope.cpp
        runtime/save/SaveArchiveReaderValidation.cpp
        runtime/save/SaveArchiveProtection.cpp
        runtime/save/SaveArchiveAuthenticity.cpp
        runtime/save/SaveCanonicalCodec.cpp
        runtime/save/SaveCanonicalScalarCodec.cpp
        runtime/save/SaveCanonicalCompositeWriter.cpp
        runtime/save/SaveCanonicalCompositeReader.cpp
        runtime/save/SaveReference.cpp
        runtime/save/SaveThumbnailArchive.cpp
        runtime/save/SaveThumbnailCodec.cpp
        runtime/save/SaveThumbnailCapture.cpp
        runtime/save/SaveThumbnailErrors.cpp
        runtime/save/SaveSlotMetadata.cpp
        runtime/save/SaveSlotIndex.cpp
        runtime/save/SaveCloudRevisionMetadata.cpp
        runtime/save/SaveCloudRevisionErrors.cpp
        runtime/save/SaveManagerProjection.cpp
        runtime/save/SaveManagerProjectionErrors.cpp
        runtime/save/SaveStorageAdapter.cpp
        runtime/save/SaveSlotCommitTransaction.cpp
        runtime/save/SaveSlotRecovery.cpp
        runtime/save/SaveStoragePolicy.cpp
        runtime/save/SaveOperation.cpp
        runtime/save/SaveCommands.cpp
        runtime/save/SaveCommandErrors.cpp
        runtime/save/SaveOperationArbiter.cpp
        runtime/save/SaveOperationRetry.cpp
        runtime/save/SaveProjectPolicy.cpp
        runtime/save/SaveSafePointCoordinator.cpp
        runtime/save/SaveCaptureBarrier.cpp
        runtime/save/SaveAutosaveScheduler.cpp
        runtime/save/SaveAutosaveCapture.cpp
        runtime/save/SaveEventTriggers.cpp
        runtime/save/SaveEventAdmission.cpp
        runtime/save/SaveTestCompositions.cpp
)
add_library(HoroEngine::Runtime ALIAS HoroRuntime)
target_compile_features(HoroRuntime PUBLIC cxx_std_20)
target_include_directories(HoroRuntime PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(HoroRuntime PUBLIC HoroEngine::SceneIdentity HoroEngine::Foundation HoroEngine::SaveApi PRIVATE nlohmann_json::nlohmann_json utf8proc miniz)
# Compile-only arithmetic has no archive link dependency or exported internal surface.
target_include_directories(HoroRuntime PRIVATE
        $<TARGET_PROPERTY:HoroRationalDurationInternal,INTERFACE_INCLUDE_DIRECTORIES>)
add_dependencies(HoroRuntime HoroRationalDurationInternal)

add_library(HoroNetworkApi STATIC
        runtime/networking/api/NetworkDebugger.cpp
        runtime/networking/api/MessageCodecRegistry.cpp
        runtime/networking/api/MessageDeliveryGate.cpp
        runtime/networking/api/NetworkAddress.cpp
        runtime/networking/api/NetworkErrors.cpp
        runtime/networking/api/NetworkTransportErrors.cpp
        runtime/networking/api/NetworkFailure.cpp
        runtime/networking/api/NetworkIoService.cpp
        runtime/networking/api/NetworkLifecycle.cpp
        runtime/networking/api/NetworkMetrics.cpp
        runtime/networking/api/NetworkMetricTelemetry.cpp
        runtime/networking/api/NetworkMetricTransport.cpp
        runtime/networking/api/NetworkObjectIdentity.cpp
        runtime/networking/api/NetworkProjectSettings.cpp
        runtime/networking/api/NetworkProjectSettingsSchema.cpp
        runtime/networking/api/NetworkProjectSettingsErrors.cpp
        runtime/networking/api/NetworkTargetCapabilities.cpp
        runtime/networking/api/NetworkTargetManifest.cpp
        runtime/networking/api/NetworkTargetManifestErrors.cpp
        runtime/networking/api/PacketBuffer.cpp
        runtime/networking/api/PacketQueue.cpp
        runtime/networking/api/ProtocolIdentityRegistry.cpp
        runtime/networking/api/ReplicationDescriptor.cpp
        runtime/networking/api/ReplicationMetadataCapture.cpp
        runtime/networking/api/ReplicationDeclarationPolicy.cpp
        runtime/networking/api/NetworkReplicationInventoryCodec.cpp
        runtime/networking/api/ReplicationDescriptorRegistry.cpp
        runtime/networking/api/ReplicationSerializer.cpp
        runtime/networking/api/ReplicationSerializerErrors.cpp
        runtime/networking/api/ReplicationRoles.cpp
        runtime/networking/api/RpcDescriptor.cpp
        runtime/networking/api/RpcDescriptorErrors.cpp
        runtime/networking/api/RpcDescriptorRegistry.cpp
        runtime/networking/api/TransportCapabilities.cpp
        runtime/networking/api/TransportBackendErrors.cpp
        runtime/networking/api/TransportBudget.cpp
)
add_library(HoroEngine::NetworkApi ALIAS HoroNetworkApi)
target_compile_features(HoroNetworkApi PUBLIC cxx_std_20)
target_link_libraries(HoroNetworkApi PUBLIC HoroEngine::Foundation)
target_include_directories(HoroNetworkApi PRIVATE $<TARGET_PROPERTY:nlohmann_json::nlohmann_json,INTERFACE_INCLUDE_DIRECTORIES>)

# Fault-injection implementations have no shipping target or installed activation surface.
if(BUILD_TESTING)
    add_library(HoroNetworkTransportNull STATIC
        runtime/networking/null/DeterministicTransport.cpp
        runtime/networking/null/NullTransportBackend.cpp)
    add_library(HoroEngine::NetworkTransportNull ALIAS HoroNetworkTransportNull)
    target_compile_features(HoroNetworkTransportNull PUBLIC cxx_std_20)
    target_link_libraries(HoroNetworkTransportNull PUBLIC HoroEngine::NetworkApi)

    add_library(HoroNetworkChaosHarness STATIC runtime/networking/null/NetworkChaosScenario.cpp)
    add_library(HoroEngine::NetworkChaosHarness ALIAS HoroNetworkChaosHarness)
    target_compile_features(HoroNetworkChaosHarness PUBLIC cxx_std_20)
    target_link_libraries(HoroNetworkChaosHarness PUBLIC HoroEngine::NetworkTransportNull)
endif()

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

add_library(HoroRuntimeUi STATIC
        runtime/ui/RuntimeUiAccessErrors.cpp
        runtime/ui/RuntimeUiAccessState.h
        runtime/ui/RuntimeUiClient.cpp
        runtime/ui/RuntimeUiService.cpp
        runtime/ui/RuntimeUiAnimatedSource.cpp
    runtime/ui/RuntimeUiTransitions.cpp
        runtime/ui/RuntimeUiScenePublication.cpp
        runtime/ui/RuntimeUiSceneRevocation.cpp
        runtime/ui/RuntimeUiCommands.cpp
        runtime/ui/RuntimeUiEvents.cpp
        runtime/ui/UiAssetDependencyInternal.h
        runtime/ui/UiErrors.cpp
        runtime/ui/UiAssetErrors.cpp
        runtime/ui/UiImageResourceErrors.cpp
        runtime/ui/UiImageResource.cpp
        runtime/ui/UiFocusErrors.cpp
        runtime/ui/UiAccessibilityErrors.cpp
        runtime/ui/UiControlErrors.cpp
        runtime/ui/UiIdentity.cpp
        runtime/ui/UiBinding.cpp
        runtime/ui/UiBindingFingerprint.cpp
        runtime/ui/UiBindingValidation.cpp
        runtime/ui/UiBindingStore.cpp
        runtime/ui/UiBindingWrites.cpp
        runtime/ui/UiBindingWriteAdmission.cpp
        runtime/ui/UiBindingStorePreparation.cpp
        runtime/ui/UiCanvasSpace.cpp
        runtime/ui/UiLocalization.cpp
        runtime/ui/UiCaptions.cpp
        runtime/ui/UiCaptionRenderer.cpp
        runtime/ui/UiCaptionSettings.cpp
        runtime/ui/UiVisualAccessibility.cpp
        runtime/ui/UiElementPresentation.cpp
        runtime/ui/UiElementAuthoringProjection.cpp
        runtime/ui/UiStyleAssetValidation.cpp
        runtime/ui/UiStyleAssetCodec.cpp
        runtime/ui/UiCoreStyleSchema.cpp
        runtime/ui/UiElementPresentationCodec.cpp
        runtime/ui/UiElementAuthoringCodec.cpp
        runtime/ui/UiElementCatalog.cpp
        runtime/ui/UiDocument.cpp
        runtime/ui/UiRuntimeInstance.cpp
        runtime/ui/UiDocumentCook.cpp
        runtime/ui/UiPresentationProfiles.cpp
        runtime/ui/UiPresentationProfileCodec.cpp
        runtime/ui/UiLayoutInspector.cpp
        runtime/ui/UiAssetLoading.cpp
        runtime/ui/UiAssetLoadingService.cpp
        runtime/ui/UiDocumentSerialization.cpp
        runtime/ui/UiDocumentLocalizationSerialization.cpp
        runtime/ui/UiDocumentSerializationOperations.cpp
        runtime/ui/UiDocumentSerializationErrors.cpp
        runtime/ui/UiDiagnostics.cpp
        runtime/ui/UiDiagnosticDescriptors.cpp
        runtime/ui/UiAccessibility.cpp
        runtime/ui/UiAccessibilityReview.cpp
        runtime/ui/UiAccessibilityReading.cpp
        runtime/ui/UiAccessibilityInteraction.cpp
        runtime/ui/UiAccessibilityChanges.cpp
        runtime/ui/UiAccessibilityAnnouncementQueue.cpp
        runtime/ui/UiAccessibilityPolicy.cpp
        runtime/ui/UiAccessibilityStorage.cpp
        runtime/ui/UiElementTree.cpp
        runtime/ui/UiEventDispatch.cpp
        runtime/ui/UiPointerCapture.cpp
        runtime/ui/UiPointerInteraction.cpp
        runtime/ui/UiPointerContact.cpp
        runtime/ui/UiAnimationOwnerPointer.cpp
        runtime/ui/UiPointerCaptureErrors.cpp
        runtime/ui/UiActions.cpp
        runtime/ui/UiActionRouter.cpp
        runtime/ui/UiAsyncActions.cpp
        runtime/ui/UiAsyncActionErrors.cpp
        runtime/ui/UiFeedback.cpp
        runtime/ui/UiFeedbackErrors.cpp
        runtime/ui/UiScreenStack.cpp
        runtime/ui/UiScreenTransition.cpp
        runtime/ui/UiRouteOperations.cpp
        runtime/ui/UiFocusGraph.cpp
        runtime/ui/UiFocusRestoration.cpp
        runtime/ui/UiFocusGraphOperations.cpp
        runtime/ui/UiFocusGraphParticipation.cpp
        runtime/ui/UiFocusSpatialNavigation.cpp
        runtime/ui/UiControls.cpp
        runtime/ui/UiControlStateMachine.cpp
        runtime/ui/UiControlStateMachinePresentation.cpp
    runtime/ui/UiControlStateMachineReload.cpp
        runtime/ui/UiHotReload.cpp
        runtime/ui/UiOverlayLifecycle.cpp
        runtime/ui/UiHudAssociation.cpp
        runtime/ui/UiSceneReconciliation.cpp
        runtime/ui/UiSceneReconciliationPreparation.cpp
        runtime/ui/UiSceneReconciliationPublication.cpp
        runtime/ui/UiHotReloadSceneRebind.cpp
        runtime/ui/UiBindingSceneRebind.cpp
        runtime/ui/UiHotReloadGeneration.cpp
        runtime/ui/UiHotReloadValidation.cpp
        runtime/ui/UiHotReloadReconciliation.cpp
        runtime/ui/UiHotReloadSource.cpp
        runtime/ui/UiHotReloadPresentation.cpp
        runtime/ui/UiControlStateMachineInput.cpp
        runtime/ui/UiLayout.cpp
        runtime/ui/UiLayoutClipping.cpp
        runtime/ui/UiLayoutClippingEngine.cpp
        runtime/ui/UiLayoutSemantics.cpp
        runtime/ui/UiLayoutArrangement.cpp
        runtime/ui/UiLayoutArrangementInternal.h
        runtime/ui/UiLayoutArrangementSupport.cpp
        runtime/ui/UiLayoutFlowArrangement.cpp
        runtime/ui/UiLayoutGridArrangement.cpp
        runtime/ui/UiLayoutTypes.cpp
        runtime/ui/UiTextLayoutErrors.cpp
        runtime/ui/UiTextLayout.cpp
        runtime/ui/UiTextLayoutOutput.cpp
        runtime/ui/UiTextLayoutPlanning.cpp
        runtime/ui/UiTextLayoutPublication.cpp
        runtime/ui/UiTextLayoutShaped.cpp
        runtime/ui/UiTextLayoutTypes.cpp
        runtime/ui/UiGlyphAtlas.cpp
        runtime/ui/UiGlyphAtlasFrameLease.cpp
        runtime/ui/UiGlyphAtlasStorage.cpp
        runtime/ui/UiGlyphAtlasValidation.cpp
        runtime/ui/UiStyle.cpp
        runtime/ui/UiAnimationTrackSampling.cpp
        runtime/ui/UiAnimationLayoutProjection.cpp
        runtime/ui/UiAnimationFrameLease.cpp
        runtime/ui/UiAnimationOwnerInput.cpp
        runtime/ui/UiAnimationOwnerLifecycle.cpp
        runtime/ui/UiAnimationOwnerAdmission.cpp
        runtime/ui/UiAnimationPublisher.cpp
        runtime/ui/UiAnimationOwnerReload.cpp
        runtime/ui/UiAnimationOwnerControlSources.cpp
        runtime/ui/UiAnimationOwnerRoutes.cpp
        runtime/ui/UiAnimationOwnerRoutePublication.cpp
        runtime/ui/UiAnimationOwnerCommands.cpp
        runtime/ui/UiAnimationOwnerClocks.cpp
        runtime/ui/UiAnimationOwnerFocusGeometry.cpp
        runtime/ui/UiAnimationOwnerPreparation.cpp
        runtime/ui/UiAnimationOwnerAttachments.cpp
        runtime/ui/UiAnimationOwnerSampling.cpp
        runtime/ui/UiAnimationOwnerPresentation.cpp
        runtime/ui/UiAnimationOwnerPublication.cpp
        runtime/ui/UiAnimationOwnerVisualState.cpp
        runtime/ui/UiAnimationAdmission.cpp
        runtime/ui/UiAnimationRouteAdmission.cpp
        runtime/ui/UiStyleHash.cpp
        runtime/ui/UiStyleRegistry.cpp
        runtime/ui/UiStyleRegistryAssignments.cpp
        runtime/ui/UiStyleResolution.cpp
        runtime/ui/UiStyleResolver.cpp
        runtime/ui/UiStyleResolverState.h
        runtime/ui/UiTheme.cpp
        runtime/ui/UiThemeSurface.cpp
        runtime/ui/UiStyleSnapshot.cpp
        runtime/ui/UiStyleValidation.cpp
        runtime/ui/UiHitTesting.cpp
        runtime/ui/UiRenderSnapshot.cpp
        runtime/ui/UiRenderPaintValidation.cpp
        runtime/ui/UiRenderGeometry.cpp
        runtime/ui/UiRenderGeometryInternal.cpp
        runtime/ui/UiPresentationReceipt.cpp
        runtime/ui/UiTextShaping.cpp
        runtime/ui/UiTextEditing.cpp
        runtime/ui/UiTextErrors.cpp
        runtime/ui/UiTextShape.cpp
        runtime/ui/UiTextShaper.cpp
        runtime/ui/UiTextSourceAnalysis.cpp
        runtime/ui/UiTextUnicode.cpp
)
add_library(HoroEngine::RuntimeUi ALIAS HoroRuntimeUi)
add_library(HoroUiAnimationRuntimeIntegration STATIC
        runtime/ui/integration/UiAnimationRuntimeParticipant.cpp
        runtime/ui/integration/UiAnimationRuntimeFrames.cpp
        runtime/ui/integration/UiAnimationRuntimeReload.cpp
        runtime/ui/integration/UiAnimationClockController.cpp)
add_library(HoroEngine::UiAnimationRuntimeIntegration ALIAS HoroUiAnimationRuntimeIntegration)
target_compile_features(HoroUiAnimationRuntimeIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroUiAnimationRuntimeIntegration PUBLIC HoroEngine::Runtime HoroEngine::RuntimeUi)
target_include_directories(HoroUiAnimationRuntimeIntegration PRIVATE
        $<TARGET_PROPERTY:HoroRationalDurationInternal,INTERFACE_INCLUDE_DIRECTORIES>)
add_dependencies(HoroUiAnimationRuntimeIntegration HoroRationalDurationInternal)
# Non-installed application-boundary source qualification; RuntimeUi retains its own dependency direction.
add_library(HoroUiAnimationIntegrationInternal INTERFACE)
target_include_directories(HoroUiAnimationIntegrationInternal INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/ui/integration>)
target_link_libraries(HoroUiAnimationIntegrationInternal INTERFACE HoroEngine::Runtime HoroEngine::RuntimeUi)


target_compile_features(HoroRuntimeUi PUBLIC cxx_std_20)
target_include_directories(HoroRuntimeUi PRIVATE ${PROJECT_SOURCE_DIR}/src/foundation/json)
target_link_libraries(HoroRuntimeUi PUBLIC HoroEngine::SceneIdentity HoroEngine::Foundation HoroEngine::Assets HoroEngine::CaptionTransport
        PRIVATE nlohmann_json::nlohmann_json utf8proc harfbuzz HoroThirdParty::Unicode)
target_include_directories(HoroRuntimeUi PRIVATE
        $<TARGET_PROPERTY:HoroRationalDurationInternal,INTERFACE_INCLUDE_DIRECTORIES>)
add_dependencies(HoroRuntimeUi HoroRationalDurationInternal)

add_library(HoroUiTemplateGraph STATIC
        ui_templates/UiTemplateDependencyGraph.cpp
        ui_templates/UiTemplateErrors.cpp
)
add_library(HoroEngine::UiTemplateGraph ALIAS HoroUiTemplateGraph)
target_compile_features(HoroUiTemplateGraph PUBLIC cxx_std_20)
target_link_libraries(HoroUiTemplateGraph PUBLIC HoroEngine::Foundation HoroEngine::Assets HoroEngine::Packages)

# Non-installed narrow source codec contract; no repository-wide src/include usage requirement is exposed.
add_library(HoroFoundationJsonInternal INTERFACE)
target_include_directories(HoroFoundationJsonInternal INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/foundation/json>)
target_link_libraries(HoroFoundationJsonInternal INTERFACE nlohmann_json::nlohmann_json)

add_library(HoroUiTemplateInstances STATIC
        ui_templates/UiTemplateModel.cpp
        ui_templates/UiTemplateCatalog.cpp
        ui_templates/UiTemplateBudget.cpp
        ui_templates/UiTemplateExpansion.cpp
        ui_templates/UiTemplateParameterValidation.cpp
        ui_templates/UiTemplateDocumentOwner.cpp
        ui_templates/UiTemplateDocumentPublication.cpp
        ui_templates/UiTemplateDocumentProjection.cpp
        ui_templates/UiTemplateArtifact.cpp
        ui_templates/UiTemplateSource.cpp
        ui_templates/UiTemplateValueCodec.cpp
        ui_templates/UiTemplateStyleCodec.cpp
        ui_templates/UiTemplateLocalizationCodec.cpp
        ui_templates/UiTemplateBindingCodec.cpp
        ui_templates/UiTemplateRecordCodec.cpp
        ui_templates/UiTemplateRichCodec.cpp
        ui_templates/UiTemplateDocumentPersistence.cpp
        ui_templates/UiTemplateSchemaCodec.cpp
)
add_library(HoroEngine::UiTemplateInstances ALIAS HoroUiTemplateInstances)
target_compile_features(HoroUiTemplateInstances PUBLIC cxx_std_20)
target_link_libraries(HoroUiTemplateInstances PUBLIC HoroEngine::UiTemplateGraph HoroEngine::RuntimeUi
        PRIVATE HoroFoundationJsonInternal nlohmann_json::nlohmann_json)

add_library(HoroProjectMutationGuard STATIC editor/project_model/ProjectMutation.cpp)
add_library(HoroEngine::ProjectMutationGuard ALIAS HoroProjectMutationGuard)
target_compile_features(HoroProjectMutationGuard PUBLIC cxx_std_20)
target_link_libraries(HoroProjectMutationGuard PUBLIC HoroEngine::Foundation)

add_library(HoroProjectAssetImportApplication STATIC application/assets/ProjectAssetImportCommitter.cpp)
add_library(HoroEngine::ProjectAssetImportApplication ALIAS HoroProjectAssetImportApplication)
target_compile_features(HoroProjectAssetImportApplication PUBLIC cxx_std_20)
target_link_libraries(HoroProjectAssetImportApplication PUBLIC HoroEngine::Assets HoroEngine::Foundation HoroEngine::ProjectMutationGuard)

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
        HoroEngine::Assets HoroEngine::PackageSecurity HoroEngine::ProjectMutationGuard)

add_library(HoroGameplayApi STATIC
        gameplay/api/NativeDecisionNode.cpp
        gameplay/api/NativePerceptionSense.cpp
        gameplay/api/PersistenceRegistration.cpp
        gameplay/api/GameEventRegistry.cpp
        gameplay/api/BehaviorTypes.cpp
        gameplay/api/GameAsset.cpp
        gameplay/api/GameAssetTypeRegistry.cpp
        gameplay/api/GameAssetValidation.cpp
        gameplay/api/GameAssetValidation.h
        gameplay/api/Component.cpp
        gameplay/api/ComponentRegistry.cpp
        gameplay/api/ComponentValidation.h
        gameplay/api/ComponentValidation.cpp
        gameplay/api/GameplayIdentityValidation.h
        gameplay/api/GameplayRegistration.cpp
        gameplay/api/ReplicationRegistration.cpp
        gameplay/api/GameServiceRegistryDetail.h
        gameplay/api/GameServiceValidation.cpp
        gameplay/api/GameServiceGraph.cpp
        gameplay/api/GameServiceSchedule.cpp
        gameplay/api/GameServiceRegistry.cpp
        gameplay/api/SystemRegistryDetail.h
        gameplay/api/SystemValidation.cpp
        gameplay/api/SystemGraph.cpp
        gameplay/api/SystemAccessValidation.cpp
        gameplay/api/SystemDescriptorValidation.cpp
        gameplay/api/SystemReachability.cpp
        gameplay/api/SystemSchedule.cpp
        gameplay/api/SystemRegistry.cpp
        gameplay/api/GameModule.cpp
        gameplay/api/GameplayComponentErrors.cpp
        gameplay/api/GameplayErrors.cpp
        gameplay/api/GameplayPhysicsErrors.cpp
        gameplay/api/GameplayCharacterErrors.cpp
)
add_library(HoroEngine::GameplayApi ALIAS HoroGameplayApi)
target_compile_features(HoroGameplayApi PUBLIC cxx_std_20)
target_include_directories(HoroGameplayApi PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(HoroGameplayApi PUBLIC HoroEngine::Foundation HoroEngine::NetworkApi HoroEngine::SaveApi HoroEngine::AI
        HoroEngine::VisualAccessibility)
target_compile_definitions(HoroGameplayApi PRIVATE
        HORO_GAMEPLAY_SDK_FINGERPRINT="${HORO_GAMEPLAY_SDK_FINGERPRINT}"
)

add_library(HoroRuntimeScene STATIC
        runtime/scene/BuiltinSceneComponents.cpp
        runtime/scene/AudioSceneExtraction.cpp
        runtime/scene/NavigationSceneComponents.cpp
        runtime/scene/NavigationSceneSources.cpp
        runtime/scene/PersistentEntityIdentity.cpp
        runtime/scene/SaveableComponentState.cpp
        runtime/scene/RestoreReferenceGraph.cpp
        runtime/scene/SceneRestoreBundle.cpp
        runtime/scene/RuntimeSceneDefinition.cpp
        runtime/scene/SavedSceneBootstrap.cpp
        runtime/scene/SaveContentRequirements.cpp
        runtime/scene/InstalledSaveContent.cpp
        runtime/scene/SaveContentReconciliation.cpp
        runtime/scene/SaveContentWorld.cpp
        runtime/scene/SaveContentSnapshot.cpp
        runtime/scene/RuntimeScene.cpp
        runtime/scene/RuntimeSceneInitialPlacement.cpp
        runtime/scene/RuntimeSceneCommandApplier.h
        runtime/scene/RuntimeSceneBaseline.cpp
        runtime/scene/RuntimeSceneBaselineCommands.cpp
        runtime/scene/SceneInstances.cpp
        runtime/scene/ActivatedSceneInstances.cpp
        runtime/scene/RuntimeSceneView.cpp
        runtime/scene/RuntimeSceneService.cpp
        runtime/scene/RuntimeSceneServicePublication.cpp
        runtime/scene/RuntimeSceneServiceRetirement.cpp
        runtime/scene/RuntimeSceneErrors.cpp
)
add_library(HoroEngine::RuntimeScene ALIAS HoroRuntimeScene)
target_compile_features(HoroRuntimeScene PUBLIC cxx_std_20)
target_include_directories(HoroRuntimeScene PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(HoroRuntimeScene PUBLIC HoroEngine::Foundation HoroEngine::Runtime HoroEngine::GameplayApi HoroEngine::RuntimeUi HoroEngine::AnimationApi)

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
        runtime/networking/NetworkWorldBindingPrefab.cpp
        runtime/networking/NetworkWorldBindingTravel.cpp
        runtime/networking/NetworkWorldOccurrenceIssuer.cpp
        runtime/networking/NetworkModeWorldState.cpp
        runtime/networking/NetworkModeWorldAuthored.cpp
        runtime/networking/NetworkModeWorldInitial.cpp
        runtime/networking/TransportBackendComposition.cpp
        runtime/networking/TransportTargetComposition.cpp
        runtime/networking/NetworkDiagnostics.cpp
        runtime/networking/AuthenticationSessionAdapter.cpp
        runtime/networking/HandshakeNegotiation.cpp
        runtime/networking/NetworkObjectMapping.cpp
        runtime/networking/NetworkTickAlignment.cpp
        runtime/networking/PeerSessionLifecycle.cpp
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
target_link_libraries(HoroNetworkRuntime PUBLIC HoroEngine::NetworkApi HoroEngine::RuntimeScene HoroEngine::Runtime HoroEngine::Security
    HoroEngine::Assets)

# Host composition sees only these two non-installed headers, never the source root.
set(HORO_NETWORK_MODE_HOST_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/network_mode_host_headers")
file(MAKE_DIRECTORY "${HORO_NETWORK_MODE_HOST_HEADERS}")
configure_file(runtime/networking/NetworkWorldBindingController.h "${HORO_NETWORK_MODE_HOST_HEADERS}/NetworkWorldBindingController.h" COPYONLY)
configure_file(runtime/networking/NetworkModeHostAccess.h "${HORO_NETWORK_MODE_HOST_HEADERS}/NetworkModeHostAccess.h" COPYONLY)
add_library(HoroNetworkModeHostInternal INTERFACE)
target_include_directories(HoroNetworkModeHostInternal INTERFACE "${HORO_NETWORK_MODE_HOST_HEADERS}")
target_link_libraries(HoroNetworkModeHostInternal INTERFACE HoroEngine::NetworkRuntime)

add_library(HoroPlayTopologyApplication STATIC
        application/network/PlayTopology.cpp
        application/network/PlayTopologyCodec.cpp
        application/network/PlayTopologyStore.cpp)
add_library(HoroEngine::PlayTopologyApplication ALIAS HoroPlayTopologyApplication)
target_compile_features(HoroPlayTopologyApplication PUBLIC cxx_std_20)
target_link_libraries(HoroPlayTopologyApplication PUBLIC HoroEngine::Foundation HoroEngine::NetworkApi
        PRIVATE HoroEngine::Platform nlohmann_json::nlohmann_json)

add_library(HoroNetworkDebuggerApplication STATIC application/network/NetworkDebugger.cpp)
add_library(HoroEngine::NetworkDebuggerApplication ALIAS HoroNetworkDebuggerApplication)
target_compile_features(HoroNetworkDebuggerApplication PUBLIC cxx_std_20)
target_link_libraries(HoroNetworkDebuggerApplication PUBLIC HoroEngine::NetworkApi)

add_library(HoroGameplayNavigationIntegration STATIC
        gameplay/runtime/GameplayFormation.cpp
        gameplay/runtime/GameplayFormationMovement.cpp
        gameplay/runtime/GameplayFormationResolution.cpp
        gameplay/runtime/GameplayNavigationContext.cpp)
add_library(HoroEngine::GameplayNavigationIntegration ALIAS HoroGameplayNavigationIntegration)
target_compile_features(HoroGameplayNavigationIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayNavigationIntegration PUBLIC HoroEngine::NavigationRuntime)

add_library(HoroGameplayRuntime STATIC
        gameplay/runtime/BehaviorLifecycleCodec.cpp
        gameplay/runtime/BehaviorRuntimeRestore.cpp
        gameplay/runtime/BehaviorRuntimeRestoreInstances.cpp
        gameplay/runtime/GameplayLifecyclePersistence.cpp
        gameplay/runtime/GameplayRestoreReferences.cpp
        gameplay/runtime/BehaviorRegistry.cpp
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
target_link_libraries(HoroGameplayRuntime PUBLIC HoroEngine::GameplayApi HoroEngine::RuntimeScene HoroEngine::Runtime PRIVATE HoroEngine::GameplayNavigationIntegration HoroEngine::RuntimeUi)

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
target_link_libraries(HoroGameplayModuleHost PUBLIC HoroEngine::GameplayRuntime PRIVATE HoroEngine::Platform HoroEngine::GameplayNavigationIntegration HoroEngine::RuntimeUi)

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
        configure_file("gameplay/lua/${header}" "${_horo_ui_lua_test_headers}/${header}" COPYONLY)
    endforeach()
    target_include_directories(HoroRuntimeUiLuaTestingInternal INTERFACE "${_horo_ui_lua_test_headers}")
    target_link_libraries(HoroRuntimeUiLuaTestingInternal INTERFACE HoroEngine::GameplayLua HoroEngine::RuntimeUi HoroEngine::GameplayNavigationIntegration HoroThirdParty::Lua)
endif()

add_library(HoroGameplayBuildContracts INTERFACE)
add_library(HoroEngine::GameplayBuildContracts ALIAS HoroGameplayBuildContracts)
target_link_libraries(HoroGameplayBuildContracts INTERFACE HoroEngine::Foundation)

add_library(HoroGameplayBuild STATIC
        application/gameplay/GameplayBuildLibraries.cpp
        application/gameplay/GameplayBuildLibraryStaging.cpp
        application/gameplay/CompilerDiagnosticParser.cpp
        application/gameplay/GameplayBuildInputs.cpp
        application/gameplay/GameplayBuildInvocation.cpp
        application/gameplay/GameplayBuildService.cpp
        application/gameplay/GameplayTestService.cpp
)
add_library(HoroEngine::GameplayBuild ALIAS HoroGameplayBuild)
target_compile_features(HoroGameplayBuild PUBLIC cxx_std_20)
target_include_directories(HoroGameplayBuild PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(HoroGameplayBuild
        PUBLIC HoroEngine::Foundation HoroEngine::GameplayBuildContracts
        PRIVATE HoroEngine::PackageSecurity HoroEngine::Platform HoroEngine::GameplayModuleHost HoroPackageContentStagingInternal nlohmann_json::nlohmann_json)
add_library(HoroEngine::GameplayLua ALIAS HoroGameplayLua)
target_compile_features(HoroGameplayLua PUBLIC cxx_std_20)
target_include_directories(HoroGameplayLua PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(HoroGameplayLua PRIVATE HoroEngine::GameplayNavigationIntegration)
target_link_libraries(HoroGameplayLua
        PUBLIC HoroEngine::GameplayRuntime
        PRIVATE HoroEngine::RuntimeUi
        PRIVATE HoroThirdParty::Lua nlohmann_json::nlohmann_json
)

add_library(HoroAssets STATIC
        runtime/assets/AssetErrors.cpp
        runtime/assets/package/AssetArchive.cpp
        runtime/assets/package/AssetChunkPlan.cpp
        runtime/assets/registry/AssetId.cpp
        runtime/assets/registry/AssetRegistry.cpp
        runtime/assets/registry/AssetRegistryPaths.cpp
        runtime/assets/registry/AssetRegistrySnapshot.cpp
        runtime/assets/runtime_provider/AssetProviderRead.h
        runtime/assets/runtime_provider/AssetProvider.cpp
        runtime/assets/preview/AssetPreviewService.cpp
        runtime/assets/cooker/AssetCookTypes.cpp
        runtime/assets/cooker/CookCatalog.cpp
        runtime/assets/cooker/builtin/HeadlessMeshCooker.cpp
        runtime/assets/cache/AssetCookCache.cpp
        runtime/assets/cache/AssetPayloadCache.cpp
        runtime/assets/cooker/AssetCookOutput.cpp
        runtime/assets/cooker/AssetCookOperationScope.cpp
        runtime/assets/cooker/AssetCookOperationScope.h
        runtime/assets/cooker/AssetCookStoragePaths.cpp
        runtime/assets/cooker/AssetCookStorageRead.cpp
        runtime/assets/cooker/AssetCookStorageRecovery.cpp
        runtime/assets/cooker/AssetCookService.cpp
        runtime/assets/cooker/AssetCookPreparation.cpp
        runtime/assets/cooker/AssetCookInputSnapshot.cpp
        runtime/assets/cooker/AssetCookKeyProjection.cpp
        runtime/assets/cooker/AssetCookTransaction.cpp
        runtime/assets/importer/AssetImporterCatalog.cpp
        runtime/assets/AssetSourcePublication.cpp
        runtime/assets/importer/AssetImportMetadata.cpp
        runtime/assets/importer/AssetImportOperation.cpp
        runtime/assets/importer/AssetImportFileFacts.cpp
        runtime/assets/importer/AssetReimport.cpp
        runtime/assets/importer/AssetReimportAdmission.cpp
        runtime/assets/importer/AssetReimportPublication.cpp
        runtime/assets/importer/builtin/obj_mesh/ObjMeshImporter.cpp
        runtime/assets/importer/builtin/obj_mesh/ObjMeshPreviewProvider.cpp
        runtime/assets/importer/builtin/fbx_mesh/FbxMeshImporter.cpp
        runtime/assets/importer/builtin/fbx_mesh/FbxMeshParser.cpp
        runtime/assets/importer/builtin/fbx_mesh/PreFracturedFbxParser.cpp
)
add_library(HoroEngine::Assets ALIAS HoroAssets)
target_compile_features(HoroAssets PUBLIC cxx_std_20)
target_include_directories(HoroAssets PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_include_directories(HoroAssets PRIVATE
        $<TARGET_PROPERTY:HoroPlatformFileApiPathInternal,INTERFACE_INCLUDE_DIRECTORIES>)
target_link_libraries(HoroAssets
        PUBLIC HoroEngine::Foundation
        PRIVATE nlohmann_json::nlohmann_json HoroThirdParty::Ufbx
)
target_link_libraries(HoroRuntimeScene PUBLIC HoroEngine::Assets)

# Non-installed identity-domain validation bridge; inert include metadata, no reverse link to its owning model.
add_library(HoroPhysicsReferenceValidationInternal INTERFACE)
target_include_directories(HoroPhysicsReferenceValidationInternal INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/scene/physics_validation>)

add_library(HoroPhysicsModel STATIC
        physics/model/surfaces/SurfaceMaterial.cpp
        physics/model/diagnostics/PhysicsErrors.cpp
        physics/model/identity/PhysicsFilterIdentity.cpp
        runtime/scene/PhysicsSceneComponents.cpp
        runtime/scene/CharacterSceneComponents.cpp
)
add_library(HoroEngine::PhysicsModel ALIAS HoroPhysicsModel)
target_compile_features(HoroPhysicsModel PUBLIC cxx_std_20)
target_link_libraries(HoroPhysicsModel PUBLIC HoroEngine::Foundation HoroEngine::Assets HoroEngine::Runtime)
# Include-only bridge: static PRIVATE link edges leak into the build-tree Gameplay SDK export (CMake 3.25).
target_include_directories(HoroPhysicsModel PRIVATE
        $<TARGET_PROPERTY:HoroPhysicsReferenceValidationInternal,INTERFACE_INCLUDE_DIRECTORIES>)
target_link_libraries(HoroRuntimeScene PUBLIC HoroEngine::PhysicsModel)

add_library(HoroAudioApi STATIC
        audio/api/AudioAcousticQuery.cpp
        audio/api/AudioAssetSchema.cpp
        audio/api/AudioBackendCapabilities.cpp
        audio/api/AudioCallbackEvents.cpp
        audio/api/AudioDeviceDiscovery.cpp
        audio/api/AudioDeviceNegotiation.cpp
        audio/api/AudioDeviceTiming.cpp
        audio/api/AudioFormat.cpp
        audio/api/AudioMediaFormatRegistry.cpp
        audio/api/MixerAssetSchema.cpp
        audio/api/AudioPlanarBlock.cpp
        audio/api/AudioErrors.cpp
        audio/api/AudioFailureErrors.cpp
        audio/api/AudioFailureRecovery.cpp
        audio/api/AudioResamplerPlan.cpp
        audio/api/AudioPlaybackRequest.cpp
        audio/api/AudioSoundReference.cpp
        audio/api/AudioStreamDecoder.cpp
        audio/api/AudioStreamDecoderErrors.cpp
        audio/api/AudioStreamingService.cpp
        audio/api/AudioStreamPcm.cpp
        audio/api/AudioStreamRenderPort.cpp
        audio/api/AudioStreamPosition.cpp
        audio/api/AudioStreamState.h
        audio/api/AudioConcurrencyGroup.cpp
        audio/api/AudioVoiceAdmission.cpp
        audio/api/AudioVoiceStateMachine.cpp
        audio/api/AudioVoiceControls.cpp
        audio/api/AudioHandleRegistry.h
)
add_library(HoroEngine::AudioApi ALIAS HoroAudioApi)
target_compile_features(HoroAudioApi PUBLIC cxx_std_20)
target_link_libraries(HoroAudioApi PUBLIC HoroEngine::Foundation HoroEngine::Assets)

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
target_link_libraries(HoroAudioCook PUBLIC HoroEngine::AudioImport HoroEngine::Assets)

# Build-tree-only contract shared privately by Audio control and concrete backend adapters.
add_library(HoroAudioBackendContract INTERFACE)
target_compile_features(HoroAudioBackendContract INTERFACE cxx_std_20)
target_include_directories(HoroAudioBackendContract INTERFACE
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/audio/backend/include>")
target_link_libraries(HoroAudioBackendContract INTERFACE HoroEngine::AudioApi)

add_library(HoroAudioCaptureBuffer STATIC
        audio/capture/AudioCaptureBuffer.cpp
        audio/capture/AudioCaptureMonitor.cpp)
target_compile_features(HoroAudioCaptureBuffer PUBLIC cxx_std_20)
target_include_directories(HoroAudioCaptureBuffer PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/audio/capture/include>")
target_link_libraries(HoroAudioCaptureBuffer PUBLIC HoroEngine::AudioApi PRIVATE HoroEngine::Security)

# Build-tree-only hook boundary shared by backend callback scopes and Horo-owned audio operations.
add_library(HoroAudioSafetyHooks STATIC
        audio/safety/AudioCallbackSafetyHooks.cpp
)
target_compile_features(HoroAudioSafetyHooks PUBLIC cxx_std_20)
target_include_directories(HoroAudioSafetyHooks PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/audio/safety/include>")

add_library(HoroAudioWatchdog STATIC
        audio/backend/AudioCallbackWatchdog.cpp
)
target_compile_features(HoroAudioWatchdog PUBLIC cxx_std_20)
target_link_libraries(HoroAudioWatchdog PUBLIC HoroAudioBackendContract HoroAudioSafetyHooks)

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

add_library(HoroAudioNull STATIC
        audio/backend/null/NullAudioBackend.cpp
)
add_library(HoroEngine::AudioNull ALIAS HoroAudioNull)
target_compile_features(HoroAudioNull PUBLIC cxx_std_20)
target_include_directories(HoroAudioNull PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/audio/backend/null/include>")
target_link_libraries(HoroAudioNull PUBLIC HoroAudioBackendContract HoroEngine::AudioCommands PRIVATE HoroAudioWatchdog)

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
            PRIVATE HoroAudioWatchdog HoroEngine::Security ${HORO_SDL3_TARGET})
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

add_library(HoroAudioDsp STATIC
        audio/api/AudioDSPNode.cpp
        audio/dsp/CoreAudioDSPNode.cpp
        audio/dsp/CoreStereoSpatialRenderer.cpp
        audio/resampling/AudioResampler.cpp
        audio/resampling/ResamplerSimd.cpp
        audio/resampling/ResamplerSimd.h
        audio/resampling/ResamplerKernel.cpp
        audio/resampling/ResamplerKernel.h
)
add_library(HoroEngine::AudioDsp ALIAS HoroAudioDsp)
target_compile_features(HoroAudioDsp PUBLIC cxx_std_20)
target_link_libraries(HoroAudioDsp PUBLIC HoroEngine::AudioApi)

add_library(HoroAudioPlayback STATIC
    audio/playback/AudioVoicePlayback.cpp
    audio/playback/AudioRepeatedPlayback.cpp
    audio/playback/AudioRepeatedPlaybackState.h
    audio/playback/PlaybackVariation.h
)
add_library(HoroEngine::AudioPlayback ALIAS HoroAudioPlayback)
target_compile_features(HoroAudioPlayback PUBLIC cxx_std_20)
target_link_libraries(HoroAudioPlayback PUBLIC HoroEngine::AudioDsp HoroEngine::AudioApi HoroEngine::AudioCommands)

add_library(HoroAudioMemory STATIC
        audio/memory/AudioMemoryPool.cpp
        audio/memory/AudioScratchArena.cpp
        audio/memory/AlignedAudioStorage.h
)
add_library(HoroEngine::AudioMemory ALIAS HoroAudioMemory)
target_compile_features(HoroAudioMemory PUBLIC cxx_std_20)
target_link_libraries(HoroAudioMemory PUBLIC HoroEngine::AudioApi PRIVATE HoroAudioSafetyHooks)

add_library(HoroAudioCommands STATIC
        audio/commands/AudioClock.cpp
        audio/commands/AudioParameterAutomation.cpp
        audio/commands/AudioCommands.cpp
        audio/commands/AudioCommandBuffer.cpp
        audio/commands/AudioCommandStaging.cpp
        audio/commands/AudioEventQueue.cpp
        audio/commands/AudioFocusPolicy.cpp
        audio/commands/AudioLifecycleReconciler.cpp
        audio/commands/ScheduledAudioCommandBatch.cpp
)
add_library(HoroEngine::AudioCommands ALIAS HoroAudioCommands)
target_compile_features(HoroAudioCommands PUBLIC cxx_std_20)
target_link_libraries(HoroAudioCommands PUBLIC HoroEngine::AudioMemory PRIVATE HoroAudioSafetyHooks)

add_library(HoroAudioMixer STATIC
        audio/mixer/MixerAutomationProjection.cpp
        audio/mixer/MixerSnapshot.cpp
        audio/mixer/MixerGraphCompiler.cpp
        audio/mixer/MixerCycleEvidence.cpp
        audio/mixer/MixerGraphRuntime.cpp
        audio/mixer/MixerRenderPlan.cpp
        audio/mixer/MixerPlanState.h
)
add_library(HoroEngine::AudioMixer ALIAS HoroAudioMixer)
target_compile_features(HoroAudioMixer PUBLIC cxx_std_20)
target_link_libraries(HoroAudioMixer PUBLIC HoroEngine::AudioDsp HoroEngine::AudioCommands)

add_library(HoroAudioVoiceRender STATIC
        audio/playback/AudioVoiceRenderRuntime.cpp
        audio/playback/AudioVoiceVirtualStream.cpp
        audio/playback/AudioVoiceRenderState.h)
add_library(HoroEngine::AudioVoiceRender ALIAS HoroAudioVoiceRender)
target_compile_features(HoroAudioVoiceRender PUBLIC cxx_std_20)
target_link_libraries(HoroAudioVoiceRender PUBLIC HoroEngine::AudioPlayback HoroEngine::AudioMixer PRIVATE HoroEngine::Security)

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
        PRIVATE HoroEngine::AudioImport HoroEngine::Security)

add_library(HoroAudioFrontend STATIC
        audio/frontend/AudioFrontend.cpp
        audio/frontend/AudioFrontendLifecycle.cpp)
add_library(HoroEngine::AudioFrontend ALIAS HoroAudioFrontend)
target_compile_features(HoroAudioFrontend PUBLIC cxx_std_20)
target_include_directories(HoroAudioFrontend PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/audio/frontend/include")
target_link_libraries(HoroAudioFrontend
        PUBLIC HoroEngine::AudioCommands
        PRIVATE HoroEngine::AudioVoiceRender HoroAudioBackendContract)

# Deliberate non-installed host-only composition; features see only AudioFrontend's public control API.
add_library(HoroAudioFrontendComposition INTERFACE)
target_include_directories(HoroAudioFrontendComposition INTERFACE
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/audio/frontend/include>")
target_link_libraries(HoroAudioFrontendComposition INTERFACE
        HoroEngine::AudioFrontend HoroEngine::AudioVoiceRender HoroAudioBackendContract)

add_library(HoroAudioMetrics STATIC
        audio/metrics/AudioMetricExtraction.cpp
        audio/metrics/AudioMetrics.cpp
        audio/metrics/AudioMetricTelemetry.cpp
)
add_library(HoroEngine::AudioMetrics ALIAS HoroAudioMetrics)
target_compile_features(HoroAudioMetrics PUBLIC cxx_std_20)
target_link_libraries(HoroAudioMetrics PUBLIC HoroEngine::AudioCommands HoroEngine::Foundation)

add_library(HoroPhysics STATIC
        physics/world/settings/PhysicsWorldBindingValidation.h
        physics/character/events/CharacterEventProjectionInternal.h
        physics/character/events/CharacterEventProjection.cpp
        physics/character/query/CharacterSurfaceInternal.h
        physics/character/events/CharacterWorldEvents.cpp
        physics/character/query/CharacterClearanceQuery.cpp
        physics/character/controller/CharacterControllerContracts.cpp
        physics/character/query/CharacterQueryContext.cpp
        physics/character/diagnostics/CharacterDebugSnapshot.cpp
        physics/character/diagnostics/CharacterDebugStorageInternal.h
        physics/character/query/CharacterPhysicsQueryAdapter.cpp
        physics/character/platform/CharacterPlatformAttachmentValidation.cpp
        physics/character/platform/CharacterPlatformAttachmentValidation.h
        physics/character/diagnostics/CharacterDiagnostics.cpp
        physics/character/controller/CharacterErrors.cpp
        physics/character/diagnostics/CharacterMetrics.cpp
        physics/character/controller/CharacterControllerRegistry.h
        physics/character/controller/CharacterFastPathStorage.h
        physics/character/controller/CharacterCapability.cpp
        physics/character/controller/CharacterCapabilityInternal.h
        physics/character/runtime/CharacterWorld.cpp
        physics/character/runtime/CharacterWorldCommandPipeline.cpp
        physics/character/runtime/CharacterWorldCommandInternal.h
        physics/character/movement/CharacterWorldMovementInternal.h
        physics/character/movement/CharacterWorldSweepInternal.h
        physics/character/movement/CharacterWorldStepInternal.h
        physics/character/platform/CharacterWorldPlatformInternal.h
        physics/character/platform/CharacterWorldCarryInternal.h
        physics/character/query/CharacterSweepPlanesInternal.h
        physics/character/runtime/CharacterWorldInternal.h
        physics/character/movement/CharacterWorldPlacementInternal.h
        physics/character/movement/CharacterWorldShapeInternal.h
        physics/character/controller/CharacterWorldSettings.cpp
        physics/model/identity/GenerationalSlotStorage.h
        physics/model/body/PhysicsBodyDescriptor.cpp
        physics/model/body/PhysicsBodyDynamics.cpp
        physics/model/identity/PhysicsCapabilities.cpp
        physics/collision/PhysicsCollisionSchema.cpp
        physics/collision/PhysicsCollisionCooker.cpp
        physics/collision/PhysicsCollisionArtifact.cpp
        physics/model/body/PhysicsConstraintDescriptor.cpp
        physics/collision/polyhedral/PhysicsCompoundArtifact.cpp
        physics/collision/polyhedral/PhysicsCompoundCook.cpp
        physics/collision/polyhedral/PhysicsConvexHullCook.cpp
        physics/collision/polyhedral/PhysicsConvexHullArtifact.cpp
        physics/collision/surfaces/PhysicsTriangleMeshCook.cpp
        physics/collision/surfaces/PhysicsTriangleMeshArtifact.cpp
        physics/collision/surfaces/PhysicsHeightFieldCook.cpp
        physics/collision/surfaces/PhysicsHeightFieldArtifact.cpp
        physics/collision/PhysicsCookedShapeCache.cpp
        physics/collision/PhysicsCookedShapeDescriptor.cpp
        physics/scene/publication/PhysicsStaticTileAdmission.cpp
        physics/model/diagnostics/PhysicsDiagnostics.cpp
        physics/model/diagnostics/PhysicsDebugSnapshot.cpp
        physics/model/identity/PhysicsDeterminismPolicy.cpp
        physics/events/PhysicsEventProjection.cpp
        physics/events/PhysicsEventProjection.h
        physics/model/identity/PhysicsHandleRegistry.h
        physics/model/identity/PhysicsIdentity.cpp
        physics/model/diagnostics/PhysicsMetrics.cpp
        physics/model/surfaces/PhysicsMaterialAsset.cpp
        physics/model/body/PhysicsMassProperties.cpp
        physics/model/body/PhysicsPose.cpp
        physics/world/query/PhysicsQuery.cpp
        physics/model/diagnostics/PhysicsSaturatingAdd.h
        physics/model/body/PhysicsShapeDescriptor.cpp
        physics/world/settings/PhysicsStepPolicy.cpp
        physics/world/settings/PhysicsTransformAuthority.cpp
        physics/world/settings/PhysicsTransformContracts.cpp
        physics/PhysicsWorld.cpp
        physics/world/query/PhysicsWorldQuery.cpp
        physics/world/query/PhysicsQueryEventCapability.cpp
        physics/PhysicsWorldInternal.h
        physics/world/lifecycle/PhysicsWorldScene.cpp
        physics/world/lifecycle/PhysicsWorldTickHelpers.h
        physics/world/settings/PhysicsWorldBudgets.cpp
        physics/world/settings/PhysicsWorldDescriptor.cpp
        physics/world/settings/PhysicsWorldSettings.cpp
)
add_library(HoroEngine::Physics ALIAS HoroPhysics)
target_compile_features(HoroPhysics PUBLIC cxx_std_20)
target_link_libraries(HoroPhysics PUBLIC HoroEngine::Foundation HoroEngine::Assets HoroEngine::PhysicsModel)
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
if(HORO_BUILD_PHYSICS_NATIVE)
    target_sources(HoroPhysics PRIVATE
        physics/canonical/runtime/CanonicalPhysicsRuntime.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimeContinuousCollision.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimeBodyCreation.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimeSceneBatch.cpp
        physics/canonical/diagnostics/CanonicalPhysicsRuntimeDebug.cpp
        physics/canonical/diagnostics/CanonicalPhysicsRuntimeContainment.cpp
        physics/canonical/diagnostics/CanonicalPhysicsRuntimeDiagnostics.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimeEvents.cpp
        physics/canonical/query/CanonicalPhysicsRuntimeQuery.cpp
        physics/canonical/query/CanonicalPhysicsRuntimeQueryFrame.cpp
        physics/canonical/query/CanonicalPhysicsRuntimeQueryResident.cpp
        physics/canonical/query/CanonicalPhysicsRuntimeQueryAuthority.cpp
        physics/canonical/query/CanonicalPhysicsRuntimeQueryBridge.cpp
        physics/canonical/diagnostics/CanonicalPhysicsRuntimeReadback.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimeScene.cpp
        physics/canonical/solver/CanonicalSolver.cpp
        physics/canonical/solver/CanonicalWorldSettings.cpp)
    target_link_libraries(HoroPhysics PRIVATE Jolt)
    set_source_files_properties(
        physics/canonical/runtime/CanonicalPhysicsRuntime.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimeContinuousCollision.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimeBodyCreation.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimeSceneBatch.cpp
        physics/canonical/diagnostics/CanonicalPhysicsRuntimeDebug.cpp
        physics/canonical/diagnostics/CanonicalPhysicsRuntimeContainment.cpp
        physics/canonical/diagnostics/CanonicalPhysicsRuntimeDiagnostics.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimeEvents.cpp
        physics/canonical/query/CanonicalPhysicsRuntimeQuery.cpp
        physics/canonical/query/CanonicalPhysicsRuntimeQueryFrame.cpp
        physics/canonical/query/CanonicalPhysicsRuntimeQueryResident.cpp
        physics/canonical/query/CanonicalPhysicsRuntimeQueryAuthority.cpp
        physics/canonical/query/CanonicalPhysicsRuntimeQueryBridge.cpp
        physics/canonical/diagnostics/CanonicalPhysicsRuntimeReadback.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimeScene.cpp
        physics/canonical/solver/CanonicalSolver.cpp
        physics/canonical/solver/CanonicalWorldSettings.cpp
        PROPERTIES
        COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/GR-;/EHs-c->;$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-fno-rtti;-fno-exceptions>")
else()
    target_sources(HoroPhysics PRIVATE physics/canonical/runtime/CanonicalPhysicsRuntimeOmitted.cpp physics/canonical/solver/CanonicalSolverOmitted.cpp)
endif()

# Portable Project catalogue authority; solver activation remains outside this target.
add_library(HoroProjectSurfaceSettings STATIC
        application/project/ProjectSurfaceSettings.cpp
        application/project/ProjectSurfaceSettingsCodec.cpp
        application/project/ProjectSurfaceSettingsLoad.cpp
)
add_library(HoroEngine::ProjectSurfaceSettings ALIAS HoroProjectSurfaceSettings)
target_compile_features(HoroProjectSurfaceSettings PUBLIC cxx_std_20)
target_link_libraries(HoroProjectSurfaceSettings
        PUBLIC HoroEngine::Application HoroEngine::PhysicsModel HoroEngine::Assets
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
        PUBLIC HoroEngine::Application HoroEngine::Physics HoroEngine::Assets
        PRIVATE HoroFoundationJsonInternal nlohmann_json::nlohmann_json)

# A single production-only header; no broad Physics source root or installed SDK surface.
set(_horo_character_scene_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/character-scene")
file(MAKE_DIRECTORY "${_horo_character_scene_headers}")
configure_file(physics/internal/CharacterScenePlacement.h "${_horo_character_scene_headers}/CharacterScenePlacement.h" COPYONLY)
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
file(WRITE "${_horo_physics_scene_host_headers}/PhysicsSceneHostAccess.h"
    "#pragma once\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/physics/internal/PhysicsSceneHostAccess.h\"\n")
add_library(HoroPhysicsSceneHostInternal INTERFACE)
target_include_directories(HoroPhysicsSceneHostInternal INTERFACE "$<BUILD_INTERFACE:${_horo_physics_scene_host_headers}>")
target_link_libraries(HoroPhysicsSceneHostInternal INTERFACE HoroEngine::PhysicsSceneIntegration)

add_library(HoroCharacterInput STATIC runtime/character/input/DesiredMotionAdapter.cpp)
add_library(HoroEngine::CharacterInput ALIAS HoroCharacterInput)
target_compile_features(HoroCharacterInput PUBLIC cxx_std_20)
target_link_libraries(HoroCharacterInput PUBLIC HoroEngine::Input HoroEngine::Physics)

add_library(HoroAI STATIC
        runtime/ai/compile/DecisionActionAdapter.cpp
        runtime/ai/compile/DecisionBlackboardRetarget.cpp
        runtime/ai/compile/DecisionCallAdapter.cpp
        runtime/ai/compile/DecisionClosureLayout.cpp
        runtime/ai/compile/DecisionCompilationBuilder.cpp
        runtime/ai/compile/DecisionCookedCodec.cpp
        runtime/ai/compile/DecisionEnvironmentIdentity.cpp
        runtime/ai/compile/DecisionGraphCompiler.cpp
        runtime/ai/compile/DecisionGraphInstance.cpp
    runtime/ai/compile/DecisionGraphReservation.cpp
        runtime/ai/compile/DecisionGraphLowering.cpp
        runtime/ai/compile/DecisionMemoryMeasure.cpp
        runtime/ai/compile/DecisionProviderAdmission.cpp
        runtime/ai/compile/DecisionSourceCodec.cpp
        runtime/ai/compile/DecisionSourceMachine.cpp
        runtime/ai/compile/DecisionSourceUtility.cpp
        runtime/ai/compile/DecisionSourceProvider.cpp
        runtime/ai/compile/DecisionUtilityLowering.cpp
        runtime/ai/compile/UtilityDecision.cpp
        runtime/ai/compile/DecisionUtilityRuntime.cpp
        runtime/ai/compile/DecisionSourceReachability.cpp
        runtime/ai/compile/DecisionSourceTree.cpp
        runtime/ai/compile/DecisionSourceValues.cpp
        runtime/ai/compile/AICanonicalStateRecord.cpp
        runtime/ai/compile/BlackboardSchemaSourceCodec.cpp
        runtime/ai/api/DecisionNodeRegistration.cpp
        runtime/ai/api/DecisionNodeExecutor.cpp
        runtime/ai/api/AICapabilityDescriptors.cpp
        runtime/ai/api/AICanonicalErrors.cpp
        runtime/ai/api/AICanonicalState.cpp
        runtime/ai/api/AIReplayEvidence.cpp
        runtime/ai/api/BlackboardCanonicalState.cpp
        runtime/ai/api/AIErrors.cpp
        runtime/ai/api/AISceneComponents.cpp
        runtime/ai/api/AISceneErrors.cpp
        runtime/ai/api/AIIdentity.cpp
        runtime/ai/api/AITaskLifecycle.cpp
        runtime/ai/api/AITaskContinuation.cpp
        runtime/ai/api/AITaskJobService.cpp
        runtime/ai/api/AITaskScheduler.cpp
        runtime/ai/api/AiReducedPopulation.cpp
        runtime/ai/api/SymbolicPlanning.cpp
        runtime/ai/api/LocalLearnedPolicy.cpp
        runtime/ai/api/NpcDialogue.cpp
        runtime/ai/api/BehaviorTree.cpp
        runtime/ai/api/BehaviorTreeExecutionPlan.cpp
        runtime/ai/api/BehaviorTreeInstance.cpp
        runtime/ai/api/DecisionWakePolicy.cpp
        runtime/ai/api/BehaviorTreeTaskExecution.cpp
        runtime/ai/api/BlackboardInstance.cpp
        runtime/ai/api/BlackboardSchema.cpp
        runtime/ai/api/DecisionAssetPlan.cpp
        runtime/ai/api/DecisionAssetValidation.cpp
        runtime/ai/api/StateMachinePlan.cpp
        runtime/ai/api/StateMachineInstance.cpp
        runtime/ai/api/EnvironmentQueryAsset.cpp
        runtime/ai/compile/EnvironmentQuerySourceCodec.cpp
        runtime/ai/api/EnvironmentQueryErrors.cpp
        runtime/ai/api/EnvironmentQueryRegistry.cpp
    runtime/ai/api/EnvironmentQueryScoring.cpp
    runtime/ai/api/UtilitySelector.cpp
        runtime/ai/api/NullAIRuntime.cpp
        runtime/ai/api/AiDecisionTaskReservation.cpp
        runtime/ai/api/PerceptionDescriptorRegistry.cpp
        runtime/ai/api/PerceptionSenseErrors.cpp
        runtime/ai/registration/PerceptionSenseGeneration.cpp
        runtime/ai/registration/PerceptionSenseInstance.cpp
        runtime/ai/api/PerceptionEventRouting.cpp
        runtime/ai/api/PerceptionErrors.cpp
        runtime/ai/api/PerceptionFiltering.cpp
        runtime/ai/api/PerceptionMemory.cpp
)
add_library(HoroEngine::AI ALIAS HoroAI)
target_compile_features(HoroAI PUBLIC cxx_std_20)
target_link_libraries(HoroAI PUBLIC HoroEngine::Foundation)

target_link_libraries(HoroRuntimeScene PUBLIC HoroEngine::AI)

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
        PUBLIC HoroEngine::AI HoroEngine::Assets HoroEngine::SceneSourceModel
        PRIVATE HoroEngine::ProjectMutationGuard HoroEngine::SceneSource HoroEngine::SceneRuntimeConversion HoroEngine::PrefabAuthoring
                HoroEngine::Application HoroEngine::PrefabProjectSettings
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
target_link_libraries(HoroAISceneIntegration PUBLIC HoroEngine::AI HoroEngine::RuntimeScene)

add_library(HoroAISaveIntegration STATIC runtime/ai/save/AISaveCapture.cpp)
add_library(HoroEngine::AISaveIntegration ALIAS HoroAISaveIntegration)
target_compile_features(HoroAISaveIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroAISaveIntegration PUBLIC HoroEngine::AISceneIntegration HoroEngine::Runtime)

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
    runtime/ai/integration/AINavigationMovementTask.cpp)
add_library(HoroEngine::AINavigationIntegration ALIAS HoroAINavigationIntegration)
target_compile_features(HoroAINavigationIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroAINavigationIntegration PUBLIC HoroEngine::AISceneIntegration HoroEngine::NavigationRuntime)

add_library(HoroGameplayPerceptionIntegration STATIC gameplay/runtime/PerceptionEventSource.cpp)
add_library(HoroEngine::GameplayPerceptionIntegration ALIAS HoroGameplayPerceptionIntegration)
target_compile_features(HoroGameplayPerceptionIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroGameplayPerceptionIntegration PUBLIC HoroEngine::AISceneIntegration HoroEngine::NetworkRuntime HoroEngine::Runtime)

add_library(HoroAnimationApi STATIC
        runtime/animation/api/AnimationActionValidation.cpp
        runtime/animation/api/AnimationActionBinding.cpp
        runtime/animation/api/AnimationBlendTreeValidation.cpp
        runtime/animation/api/AnimationBlendTreeBinding.cpp
        runtime/animation/api/AnimationGraphStateValidation.cpp
        runtime/animation/api/AnimationGraphStateBinding.cpp
        runtime/animation/api/AnimationGraph.cpp
        runtime/animation/api/AnimationGraphAdmission.cpp
        runtime/animation/api/AnimationGraphBinding.cpp
        runtime/animation/api/AnimationGraphNodeValidation.cpp
        runtime/animation/api/AnimationCompression.cpp
        runtime/animation/api/AnimationClip.cpp
        runtime/animation/api/AnimationClipEventValidation.cpp
        runtime/animation/api/AnimationClipDiagnostics.cpp
        runtime/animation/api/AnimationComponents.cpp
        runtime/animation/api/AnimationErrors.cpp
        runtime/animation/api/AnimationIdentity.cpp
        runtime/animation/api/PoseStorage.cpp
        runtime/animation/api/SkeletonAsset.cpp
        runtime/animation/api/SkeletalMeshSkinning.cpp
)
add_library(HoroEngine::AnimationApi ALIAS HoroAnimationApi)
target_compile_features(HoroAnimationApi PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationApi PUBLIC HoroEngine::Foundation HoroEngine::Assets)

add_library(HoroAnimationEditorModel STATIC editor/animation/AnimationPreviewSession.cpp)
add_library(HoroEngine::AnimationEditorModel ALIAS HoroAnimationEditorModel)
target_compile_features(HoroAnimationEditorModel PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationEditorModel PUBLIC HoroEngine::AnimationApi)

add_library(HoroAnimationStateMachineInternal INTERFACE)
target_include_directories(HoroAnimationStateMachineInternal INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/runtime/animation/state_machine)

set(_horo_animation_blend_tree_headers "${CMAKE_CURRENT_BINARY_DIR}/animation_blend_tree_headers")
file(MAKE_DIRECTORY "${_horo_animation_blend_tree_headers}")
file(GENERATE OUTPUT "${_horo_animation_blend_tree_headers}/AnimationBlendTreeGeometry.h"
    CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/runtime/animation/api/AnimationBlendTreeGeometry.h\"\n")
add_library(HoroAnimationBlendTreeMathInternal INTERFACE)
target_include_directories(HoroAnimationBlendTreeMathInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_animation_blend_tree_headers}>")
target_link_libraries(HoroAnimationBlendTreeMathInternal INTERFACE HoroEngine::AnimationApi)

set(_horo_animation_graph_commit_headers "${CMAKE_CURRENT_BINARY_DIR}/animation_graph_commit_headers")
file(MAKE_DIRECTORY "${_horo_animation_graph_commit_headers}")
file(GENERATE OUTPUT "${_horo_animation_graph_commit_headers}/AnimationGraphSceneCommitAccess.h"
    CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/runtime/animation/internal/AnimationGraphSceneCommitAccess.h\"\n")
add_library(HoroAnimationGraphCommitInternal INTERFACE)
target_include_directories(HoroAnimationGraphCommitInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_animation_graph_commit_headers}>")
target_link_libraries(HoroAnimationGraphCommitInternal INTERFACE HoroEngine::AnimationApi)

set(_horo_animation_clip_program_headers "${CMAKE_CURRENT_BINARY_DIR}/animation_clip_program_headers")
file(MAKE_DIRECTORY "${_horo_animation_clip_program_headers}")
file(GENERATE OUTPUT "${_horo_animation_clip_program_headers}/AnimationClipSceneProgramAccess.h"
    CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/runtime/animation/api/AnimationClipSceneProgramAccess.h\"\n")
add_library(HoroAnimationClipProgramInternal INTERFACE)
target_include_directories(HoroAnimationClipProgramInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_animation_clip_program_headers}>")
target_link_libraries(HoroAnimationClipProgramInternal INTERFACE HoroEngine::AnimationApi)

add_library(HoroAnimationRuntime STATIC
        runtime/animation/runtime/AnimationActionPreparation.cpp
        runtime/animation/runtime/AnimationActionCommands.cpp
        runtime/animation/runtime/AnimationActionTraversal.cpp
        runtime/animation/runtime/AnimationActionExecution.cpp
        runtime/animation/runtime/AnimationActionPublication.cpp
        runtime/animation/runtime/AnimationClipNotifyPreparation.cpp
        runtime/animation/runtime/AnimationClipNotifyIntervals.cpp
        runtime/animation/runtime/AnimationClipNotifyTraversal.cpp
        runtime/animation/runtime/AnimationClipNotifyQueues.cpp
        runtime/animation/runtime/AnimationClipNotifyLifecycle.cpp
        runtime/animation/runtime/AnimationBlendTreePreparation.cpp
        runtime/animation/runtime/AnimationBlendTreeWeights.cpp
        runtime/animation/runtime/AnimationBlendTreeExecution.cpp
        runtime/animation/runtime/AnimationGraphSync.cpp
        runtime/animation/runtime/AnimationGraphSyncMapping.cpp
        runtime/animation/runtime/AnimationGraphStateExecution.cpp
        runtime/animation/runtime/AnimationGraphStateBranches.cpp
        runtime/animation/state_machine/AnimationStateMachineValidation.cpp
        runtime/animation/state_machine/AnimationStateMachineSelection.cpp
        runtime/animation/state_machine/AnimationStateMachineStep.cpp
        runtime/animation/runtime/AnimationParameterCurve.cpp
        runtime/animation/runtime/AnimationGraphInstance.cpp
        runtime/animation/runtime/AnimationPoseComposition.cpp
        runtime/animation/runtime/AnimationGraphExecution.cpp
        runtime/animation/runtime/AnimationGraphRootMotion.cpp)
add_library(HoroEngine::AnimationRuntime ALIAS HoroAnimationRuntime)
target_compile_features(HoroAnimationRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationRuntime PUBLIC HoroEngine::AnimationApi)
target_link_libraries(HoroAnimationRuntime PRIVATE HoroAnimationStateMachineInternal
    HoroAnimationBlendTreeMathInternal HoroAnimationGraphCommitInternal)

add_library(HoroAnimationGraphSourceCodec STATIC
        runtime/animation/source/AnimationGraphSourceRead.cpp
        runtime/animation/source/AnimationGraphSourceWrite.cpp)
add_library(HoroEngine::AnimationGraphSourceCodec ALIAS HoroAnimationGraphSourceCodec)
target_compile_features(HoroAnimationGraphSourceCodec PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationGraphSourceCodec PUBLIC HoroEngine::AnimationApi PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroAnimationCookedAssets STATIC
        runtime/animation/cooked/AnimationCookedErrors.cpp
        runtime/animation/cooked/AnimationCookedFormat.cpp
        runtime/animation/cooked/AnimationCookedPayload.cpp
        runtime/animation/cooked/AnimationCookedStrings.cpp)
add_library(HoroEngine::AnimationCookedAssets ALIAS HoroAnimationCookedAssets)
target_compile_features(HoroAnimationCookedAssets PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationCookedAssets
        PUBLIC HoroEngine::AnimationApi HoroEngine::Assets HoroEngine::Foundation
        PRIVATE utf8proc)

set(_horo_animation_clip_payload_headers "${CMAKE_CURRENT_BINARY_DIR}/animation_clip_payload_headers")
file(MAKE_DIRECTORY "${_horo_animation_clip_payload_headers}")
file(GENERATE OUTPUT "${_horo_animation_clip_payload_headers}/AnimationClipPayloadBinding.h"
    CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/runtime/animation/cooked/AnimationClipPayloadBinding.h\"\n")
add_library(HoroAnimationClipPayloadBindingInternal INTERFACE)
target_include_directories(HoroAnimationClipPayloadBindingInternal INTERFACE
        "$<BUILD_INTERFACE:${_horo_animation_clip_payload_headers}>")
target_link_libraries(HoroAnimationClipPayloadBindingInternal INTERFACE HoroEngine::AnimationCookedAssets)

# Offline source codecs share the canonical portable field codec through one
# non-installed header contract; no runtime target acquires a JSON dependency.
set(_horo_animation_cooked_field_headers "${CMAKE_CURRENT_BINARY_DIR}/animation_cooked_field_headers")
file(MAKE_DIRECTORY "${_horo_animation_cooked_field_headers}")
file(GENERATE OUTPUT "${_horo_animation_cooked_field_headers}/AnimationCookedFields.h"
    CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/runtime/animation/cooked/AnimationCookedFields.h\"\n")
add_library(HoroAnimationCookedFieldsInternal INTERFACE)
target_include_directories(HoroAnimationCookedFieldsInternal INTERFACE
        "$<BUILD_INTERFACE:${_horo_animation_cooked_field_headers}>")
target_link_libraries(HoroAnimationCookedFieldsInternal INTERFACE HoroEngine::AnimationCookedAssets)

add_library(HoroAnimationAssetSourceCodec STATIC
        runtime/animation/source/AnimationAssetSource.cpp
        runtime/animation/source/AnimationAssetSourceTransport.cpp)
add_library(HoroEngine::AnimationAssetSourceCodec ALIAS HoroAnimationAssetSourceCodec)
target_compile_features(HoroAnimationAssetSourceCodec PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationAssetSourceCodec
        PUBLIC HoroEngine::AnimationCookedAssets
        PRIVATE HoroAnimationCookedFieldsInternal nlohmann_json::nlohmann_json)

set(_horo_animation_source_internal_headers "${CMAKE_CURRENT_BINARY_DIR}/animation_source_internal_headers")
file(MAKE_DIRECTORY "${_horo_animation_source_internal_headers}")
foreach(header AnimationAssetSourceInternal.h AnimationGraphSourceInternal.h)
    file(GENERATE OUTPUT "${_horo_animation_source_internal_headers}/${header}"
        CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/runtime/animation/source/${header}\"\n")
endforeach()
add_library(HoroAnimationSourceCodecInternal INTERFACE)
target_include_directories(HoroAnimationSourceCodecInternal INTERFACE
        "$<BUILD_INTERFACE:${_horo_animation_source_internal_headers}>")
target_link_libraries(HoroAnimationSourceCodecInternal INTERFACE
        HoroEngine::AnimationAssetSourceCodec HoroEngine::AnimationGraphSourceCodec
        HoroAnimationCookedFieldsInternal nlohmann_json::nlohmann_json)

add_library(HoroAnimationAssetCook STATIC
        runtime/animation/cook/AnimationAssetCook.cpp
        runtime/animation/cook/AnimationAssetCookPreparation.cpp
        runtime/animation/cook/AnimationAssetCookProjection.cpp)
add_library(HoroEngine::AnimationAssetCook ALIAS HoroAnimationAssetCook)
target_compile_features(HoroAnimationAssetCook PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationAssetCook
        PUBLIC HoroEngine::AnimationAssetSourceCodec HoroEngine::Assets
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

add_library(HoroPCG STATIC
        runtime/pcg/api/PCGNodeCatalog.cpp
        runtime/pcg/api/PCGCpuEvaluator.cpp
        runtime/pcg/api/PCGCpuNodeDispatch.cpp
        runtime/pcg/api/PCGCookedPlan.cpp
        runtime/pcg/api/PCGErrors.cpp
        runtime/pcg/api/PCGGenerationPlan.cpp
        runtime/pcg/api/PCGGraphAsset.cpp
        runtime/pcg/api/PCGGraphAssetSerialization.cpp
        runtime/pcg/api/PCGGraphAssetValidation.cpp
        runtime/pcg/api/PCGGraphValidation.cpp
        runtime/pcg/api/PCGIdentity.cpp
        runtime/pcg/api/PCGPointSchema.cpp
        runtime/pcg/api/PCGPointCloudWorkspace.cpp
        runtime/pcg/api/PCGPointTransformation.cpp
        runtime/pcg/api/PCGPointTransformationKernels.cpp
        runtime/pcg/api/PCGPointNoise.cpp
        runtime/pcg/api/PCGPointFiltering.cpp
        runtime/pcg/api/PCGPointFilteringKernels.cpp
        runtime/pcg/api/PCGPointGeneration.cpp
        runtime/pcg/api/PCGPointGenerationAdmission.cpp
        runtime/pcg/api/PCGPointGenerationKernels.cpp
        runtime/pcg/api/PCGPointIdentity.cpp
        runtime/pcg/api/PCGProvenance.cpp
        runtime/pcg/api/PCGSpatialSnapshot.cpp
        runtime/pcg/api/PCGRegistry.cpp
        runtime/pcg/api/PCGAsyncOperation.cpp
)
add_library(HoroEngine::PCG ALIAS HoroPCG)
target_compile_features(HoroPCG PUBLIC cxx_std_20)
target_link_libraries(HoroPCG PUBLIC HoroEngine::Foundation)

add_library(HoroPCGTerrainAdapter STATIC
        runtime/pcg/terrain/TerrainInputSnapshot.cpp
)
add_library(HoroEngine::PCGTerrainAdapter ALIAS HoroPCGTerrainAdapter)
target_compile_features(HoroPCGTerrainAdapter PUBLIC cxx_std_20)
target_link_libraries(HoroPCGTerrainAdapter PUBLIC HoroEngine::PCG HoroEngine::TerrainApi)

add_library(HoroPCGSceneAdapter STATIC runtime/pcg/scene/SceneOutputAdapter.cpp)
add_library(HoroEngine::PCGSceneAdapter ALIAS HoroPCGSceneAdapter)
target_compile_features(HoroPCGSceneAdapter PUBLIC cxx_std_20)
target_link_libraries(HoroPCGSceneAdapter
        PUBLIC HoroEngine::PCG HoroEngine::SceneSource
        PRIVATE nlohmann_json::nlohmann_json
)

add_library(HoroVfxSimulationData STATIC runtime/vfx/simulation/ParticleSimulationData.cpp)
add_library(HoroEngine::VfxSimulationData ALIAS HoroVfxSimulationData)
target_compile_features(HoroVfxSimulationData PUBLIC cxx_std_20)
target_link_libraries(HoroVfxSimulationData PUBLIC HoroEngine::Foundation)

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
        runtime/vfx/api/VfxErrors.cpp
        runtime/vfx/api/VfxIdentity.cpp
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
        PUBLIC HoroEngine::Foundation HoroEngine::Assets HoroEngine::VfxSimulationData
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
        PUBLIC HoroEngine::GameplayApi HoroEngine::VfxApi HoroEngine::Assets
        PRIVATE nlohmann_json::nlohmann_json)

# Trusted host controls stay outside the optional gameplay SDK client surface.
set(HORO_GAMEPLAY_VFX_HOST_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/gameplay_vfx_host_headers")
file(MAKE_DIRECTORY "${HORO_GAMEPLAY_VFX_HOST_HEADERS}")
configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/gameplay/vfx/GameplayVfxHostAccess.h"
        "${HORO_GAMEPLAY_VFX_HOST_HEADERS}/GameplayVfxHostAccess.h"
        COPYONLY)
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
target_link_libraries(HoroDestructionApi PUBLIC HoroEngine::Foundation HoroEngine::Assets)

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
target_link_libraries(HoroDestructionCook PUBLIC HoroEngine::DestructionApi HoroEngine::Assets)
# Packaged artifact codec contains no source geometry or offline cook implementation.
add_library(HoroDestructionCollisionArtifacts STATIC runtime/destruction/cook/ChunkCollisionArtifact.cpp)
add_library(HoroEngine::DestructionCollisionArtifacts ALIAS HoroDestructionCollisionArtifacts)
target_compile_features(HoroDestructionCollisionArtifacts PUBLIC cxx_std_20)
target_link_libraries(HoroDestructionCollisionArtifacts PUBLIC HoroEngine::DestructionApi HoroEngine::Physics)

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
        runtime/destruction/save/DestructionSaveCapture.cpp
        runtime/destruction/save/DestructionSaveCodec.cpp
        runtime/destruction/save/DestructionSaveAdapter.cpp)
add_library(HoroEngine::DestructionSaveIntegration ALIAS HoroDestructionSaveIntegration)
target_compile_features(HoroDestructionSaveIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroDestructionSaveIntegration PUBLIC HoroEngine::DestructionRuntime HoroEngine::Runtime)

add_library(HoroDestructionApplication STATIC application/destruction/DestructionEventDispatcher.cpp)
add_library(HoroEngine::DestructionApplication ALIAS HoroDestructionApplication)
target_compile_features(HoroDestructionApplication PUBLIC cxx_std_20)
target_link_libraries(HoroDestructionApplication PUBLIC HoroEngine::DestructionRuntime)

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
        runtime/cinematic/model/CurveSampling.cpp
        runtime/cinematic/model/CinematicErrors.cpp
        runtime/cinematic/model/CinematicIdentity.cpp
        runtime/cinematic/model/EventTrack.cpp
        runtime/cinematic/model/EventTrackErrors.cpp
        runtime/cinematic/model/PropertyTrack.cpp
        runtime/cinematic/model/SequenceAsset.cpp
        runtime/cinematic/model/SequenceAssetCook.cpp
        runtime/cinematic/model/TransformTrack.cpp
)
add_library(HoroEngine::CinematicModel ALIAS HoroCinematicModel)
target_compile_features(HoroCinematicModel PUBLIC cxx_std_20)
target_include_directories(HoroCinematicModel PRIVATE ${PROJECT_SOURCE_DIR}/src/foundation/json)
target_link_libraries(HoroCinematicModel
        PUBLIC HoroEngine::Foundation HoroEngine::Runtime HoroEngine::Assets
        PRIVATE nlohmann_json::nlohmann_json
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
target_link_libraries(HoroCameraRuntime PUBLIC HoroEngine::RuntimeScene HoroEngine::RenderApi)

add_library(HoroCinematicCameraRuntime STATIC runtime/cinematic/camera/CameraCutRuntime.cpp)
add_library(HoroEngine::CinematicCameraRuntime ALIAS HoroCinematicCameraRuntime)
target_compile_features(HoroCinematicCameraRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroCinematicCameraRuntime PUBLIC HoroEngine::CinematicRuntime HoroEngine::CameraRuntime)

add_library(HoroNavigationApi STATIC
        runtime/navigation/api/NavMeshData.cpp
        runtime/navigation/api/NavigationAreas.cpp
        runtime/navigation/api/NavigationAgentProfiles.cpp
        runtime/navigation/api/NavigationBakeFingerprint.cpp
        runtime/navigation/api/NavigationBakeInput.cpp
        runtime/navigation/api/NavigationBakeInputSnapshot.cpp
        runtime/navigation/api/NavigationCapabilities.cpp
        runtime/navigation/api/NavigationDataSerialization.cpp
        runtime/navigation/api/NavigationDataSerializationDecode.cpp
        runtime/navigation/api/NavigationDataSerializationMigration.cpp
        runtime/navigation/api/NavigationDefinition.cpp
        runtime/navigation/api/NavigationDefinitionSerialization.cpp
        runtime/navigation/api/NavigationDefinitionDecode.cpp
        runtime/navigation/api/NavigationDynamicErrors.cpp
        runtime/navigation/api/NavigationErrors.cpp
        runtime/navigation/api/NavigationErrorsScene.cpp
        runtime/navigation/api/NavigationIdentity.cpp
        runtime/navigation/api/NavigationLinkValidation.cpp
        runtime/navigation/api/NavigationLinkValidationSnapshot.cpp
        runtime/navigation/api/NavigationLinkBoundaryAnchors.cpp
        runtime/navigation/api/NavigationOutcomes.cpp
        runtime/navigation/api/NavigationProjectProfiles.cpp
        runtime/navigation/api/NavigationSettingsErrors.cpp
        runtime/navigation/api/NavigationSourceGeometry.cpp
        runtime/navigation/api/NavigationTileDependencies.cpp
        runtime/navigation/api/NavigationTileArtifact.cpp
        runtime/navigation/api/NavigationTileSetCodec.cpp
        runtime/navigation/api/NavigationTileSetProfileCodec.cpp
)
add_library(HoroEngine::NavigationApi ALIAS HoroNavigationApi)
target_compile_features(HoroNavigationApi PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationApi PUBLIC HoroEngine::Foundation)
target_link_libraries(HoroRuntimeScene PUBLIC HoroEngine::NavigationApi)

add_library(HoroNavigationRuntime STATIC
        runtime/navigation/runtime/NavigationBakeJobs.cpp
        runtime/navigation/runtime/NavigationCrowdBatch.cpp
        runtime/navigation/runtime/NavigationCrowdDiagnostics.cpp
        runtime/navigation/runtime/NavigationCrowdOverload.cpp
        runtime/navigation/runtime/NavigationCrowdRelevance.cpp
        runtime/navigation/runtime/NavigationCrowdSnapshot.cpp
        runtime/navigation/runtime/NavigationCrowdSnapshotGather.cpp
        runtime/navigation/runtime/NavigationCrowdSnapshotPartition.cpp
        runtime/navigation/runtime/NavigationDynamicRegistry.cpp
        runtime/navigation/runtime/NavigationDynamicRegistryCommit.cpp
        runtime/navigation/runtime/NavigationDynamicRegistrySnapshot.cpp
        runtime/navigation/runtime/NavigationObstacleOverlay.cpp
        runtime/navigation/runtime/NavigationAgentRegistry.cpp
        runtime/navigation/runtime/NavigationTraversalReservations.cpp
        runtime/navigation/runtime/NavigationTraversalCatalog.cpp
        runtime/navigation/runtime/NavigationMovement.cpp
        runtime/navigation/runtime/NavigationMovementUpdate.cpp
        runtime/navigation/runtime/NavigationVelocityPipeline.cpp
        runtime/navigation/runtime/NavigationPathPolicy.cpp
        runtime/navigation/runtime/NavigationCoordinator.cpp
        runtime/navigation/runtime/NavigationCoordinatorState.cpp
        runtime/navigation/runtime/NavigationRuntimeQueues.cpp
        runtime/navigation/runtime/NavigationRuntimeRebuildJobs.cpp
        runtime/navigation/runtime/NavigationRuntimeTileRebuild.cpp
        runtime/navigation/runtime/NavigationWorldLifecycle.cpp
)
add_library(HoroEngine::NavigationRuntime ALIAS HoroNavigationRuntime)
target_compile_features(HoroNavigationRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationRuntime PUBLIC HoroEngine::NavigationApi)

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
target_link_libraries(HoroNavigationSceneIntegration PUBLIC HoroEngine::NavigationRuntime HoroEngine::RuntimeScene)

add_library(HoroProjectAssetRegistrySource STATIC application/assets/ProjectAssetRegistrySource.cpp)
add_library(HoroEngine::ProjectAssetRegistrySource ALIAS HoroProjectAssetRegistrySource)
target_compile_features(HoroProjectAssetRegistrySource PUBLIC cxx_std_20)
target_link_libraries(HoroProjectAssetRegistrySource PUBLIC HoroEngine::Assets HoroEngine::ProjectReadFilesApi)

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
target_link_libraries(HoroNavigationBakeService PUBLIC HoroEngine::NavigationRuntime HoroEngine::Assets HoroEngine::Platform HoroEngine::Runtime
        PRIVATE nlohmann_json::nlohmann_json)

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
target_link_libraries(HoroNavigationBakeAutomation PUBLIC HoroEngine::ProjectSettings HoroEngine::SceneSource
        HoroEngine::Assets HoroEngine::ProjectReadFilesApi HoroEngine::NavigationApi HoroEngine::Physics
        HoroEngine::NavigationBakeService
        PRIVATE HoroEngine::ProjectAssetRegistrySource)

add_library(HoroXRApi STATIC
        runtime/xr/api/XRCapabilities.cpp
        runtime/xr/api/XRContract.cpp
        runtime/xr/api/XRErrors.cpp
        runtime/xr/api/XRIdentity.cpp
        runtime/xr/api/XRLoaderPreflight.cpp
        runtime/xr/api/XRSpacePose.cpp
        runtime/xr/api/XRHandTracking.cpp
        runtime/xr/api/XRInteraction.cpp
        runtime/xr/api/XRLightProjection.cpp
        runtime/xr/api/XRPlaneTracking.cpp
        runtime/xr/api/XRSpatialHitTest.cpp
        runtime/xr/api/XRTrackingSnapshot.cpp
        runtime/xr/api/XRViewRenderPlan.cpp
        runtime/xr/api/XRMultiviewScene.cpp
)
add_library(HoroEngine::XRApi ALIAS HoroXRApi)
target_compile_features(HoroXRApi PUBLIC cxx_std_20)
target_link_libraries(HoroXRApi PUBLIC HoroEngine::Foundation HoroEngine::RenderApi)

add_library(HoroNavigationCellContent STATIC
        runtime/navigation/integration/NavigationCellTileSelection.cpp
)
add_library(HoroEngine::NavigationCellContent ALIAS HoroNavigationCellContent)
target_compile_features(HoroNavigationCellContent PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationCellContent PUBLIC HoroEngine::NavigationApi HoroEngine::Assets)

add_library(HoroNavigationAssetSceneIntegration STATIC
        runtime/navigation/integration/NavMeshAssetLoading.cpp
        runtime/navigation/integration/NavigationAssetSceneActivation.cpp
)
add_library(HoroEngine::NavigationAssetSceneIntegration ALIAS HoroNavigationAssetSceneIntegration)
target_compile_features(HoroNavigationAssetSceneIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationAssetSceneIntegration PUBLIC HoroEngine::NavigationSceneIntegration HoroEngine::Assets)

add_library(HoroNavigationContentIntegration STATIC
        application/navigation/NavigationContentIntegration.cpp
        application/navigation/NavigationContentAdmission.cpp
        application/navigation/NavigationContentSmoke.cpp
)
add_library(HoroEngine::NavigationContentIntegration ALIAS HoroNavigationContentIntegration)
target_compile_features(HoroNavigationContentIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationContentIntegration PUBLIC HoroEngine::Application HoroEngine::NavigationAssetSceneIntegration
        PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroXRRuntime STATIC
        runtime/xr/runtime/XRProjectSettings.cpp
        runtime/xr/runtime/XRFeatureNegotiation.cpp
        runtime/xr/runtime/XRFakeRuntime.cpp
        runtime/xr/runtime/XRFakeRuntimeHostComposition.cpp
        runtime/xr/runtime/XRFrameLifecycle.cpp
        runtime/xr/runtime/XRReprojection.cpp
        runtime/xr/runtime/XRSessionErrors.cpp
        runtime/xr/runtime/XRSessionLifecycle.cpp
        runtime/xr/runtime/XRSpatialAnchors.cpp
        runtime/xr/runtime/XRSessionHostControl.cpp
        runtime/xr/runtime/XRTrackingPublication.cpp
)
add_library(HoroEngine::XRRuntime ALIAS HoroXRRuntime)
target_compile_features(HoroXRRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroXRRuntime PUBLIC HoroEngine::XRApi)

add_library(HoroXRAnchorSaveIntegration STATIC runtime/xr/runtime/XRAnchorPersistence.cpp)
add_library(HoroEngine::XRAnchorSaveIntegration ALIAS HoroXRAnchorSaveIntegration)
target_compile_features(HoroXRAnchorSaveIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroXRAnchorSaveIntegration PUBLIC HoroEngine::XRRuntime HoroEngine::Runtime)

# Backend-neutral runtime publication is available only to explicit, non-installed host composition.
set(_horo_xr_runtime_host_headers "${CMAKE_CURRENT_BINARY_DIR}/xr_runtime_host_headers")
file(MAKE_DIRECTORY "${_horo_xr_runtime_host_headers}")
configure_file(runtime/xr/runtime/host/XRTrackingPublication.h
    "${_horo_xr_runtime_host_headers}/XRTrackingPublication.h" COPYONLY)
configure_file(runtime/xr/runtime/host/XRSessionHostControl.h
    "${_horo_xr_runtime_host_headers}/XRSessionHostControl.h" COPYONLY)
configure_file(runtime/xr/runtime/host/XRFakeRuntimeHostComposition.h
    "${_horo_xr_runtime_host_headers}/XRFakeRuntimeHostComposition.h" COPYONLY)
add_library(HoroXRRuntimeHostInterface INTERFACE)
target_include_directories(HoroXRRuntimeHostInterface INTERFACE "${_horo_xr_runtime_host_headers}")
target_link_libraries(HoroXRRuntimeHostInterface INTERFACE HoroEngine::XRRuntime)
target_compile_features(HoroXRRuntimeHostInterface INTERFACE cxx_std_20)

# Explicit host-composed XR/Input adapter; neither core module depends back on it.
add_library(HoroXRInputBindings STATIC runtime/xr/input/XRActionBindings.cpp runtime/xr/input/XRInputProjection.cpp)
add_library(HoroEngine::XRInputBindings ALIAS HoroXRInputBindings)
target_compile_features(HoroXRInputBindings PUBLIC cxx_std_20)
target_link_libraries(HoroXRInputBindings PUBLIC HoroEngine::XRApi HoroEngine::Input)

add_library(HoroXRCharacterLocomotion STATIC
    runtime/xr/locomotion/XRCharacterLocomotion.cpp
    runtime/xr/locomotion/XRLocomotionPolicy.cpp
)
add_library(HoroEngine::XRCharacterLocomotion ALIAS HoroXRCharacterLocomotion)
target_compile_features(HoroXRCharacterLocomotion PUBLIC cxx_std_20)
target_link_libraries(HoroXRCharacterLocomotion PUBLIC HoroEngine::XRApi HoroEngine::Input HoroEngine::Physics HoroEngine::Runtime)

# Headset-free development is explicit composition above canonical XR and Input owners.
add_library(HoroXRSimulator STATIC
        runtime/xr/simulator/XRSimulatorScenario.cpp
        runtime/xr/simulator/XRSimulatorScenarioEncode.cpp
        runtime/xr/simulator/XRSimulatorScenarioDecode.cpp
        runtime/xr/simulator/XRSimulatorBindings.cpp
        runtime/xr/simulator/XRSimulatorRuntime.cpp
        runtime/xr/simulator/XRSimulatorStream.cpp
        runtime/xr/simulator/XRSimulatorCapture.cpp
)
add_library(HoroEngine::XRSimulator ALIAS HoroXRSimulator)
target_compile_features(HoroXRSimulator PUBLIC cxx_std_20)
target_link_libraries(HoroXRSimulator PUBLIC HoroEngine::XRRuntime HoroEngine::XRInputBindings
        PRIVATE HoroXRRuntimeHostInterface nlohmann_json::nlohmann_json)

set(_horo_xr_simulator_host_headers "${CMAKE_CURRENT_BINARY_DIR}/xr_simulator_host_headers")
file(MAKE_DIRECTORY "${_horo_xr_simulator_host_headers}")
configure_file(runtime/xr/simulator/host/XRSimulatorHostComposition.h
    "${_horo_xr_simulator_host_headers}/XRSimulatorHostComposition.h" COPYONLY)
add_library(HoroXRSimulatorHostInterface INTERFACE)
target_include_directories(HoroXRSimulatorHostInterface INTERFACE "${_horo_xr_simulator_host_headers}")
target_link_libraries(HoroXRSimulatorHostInterface INTERFACE HoroEngine::XRSimulator)
target_compile_features(HoroXRSimulatorHostInterface INTERFACE cxx_std_20)

if(HORO_BUILD_XR_OPENXR)
    # Deliberate non-installed native composition boundary. Only explicit host
    # adapters see native types; XRApi/XRRuntime remain backend-neutral.
    add_library(HoroXROpenXRHostInterface INTERFACE)
    target_include_directories(HoroXROpenXRHostInterface INTERFACE
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/xr/openxr/host>")
    target_link_libraries(HoroXROpenXRHostInterface INTERFACE
        HoroEngine::XRRuntime HoroEngine::XRInputBindings HoroEngine::Platform HoroOpenXRHeaders)
    target_compile_features(HoroXROpenXRHostInterface INTERFACE cxx_std_20)

    if(HORO_BUILD_XR_META_QUEST)
        add_library(HoroXRMetaQuestInternal OBJECT runtime/xr/openxr/modules/meta_quest/MetaQuestPassthrough.cpp)
        target_link_libraries(HoroXRMetaQuestInternal PRIVATE HoroXROpenXRHostInterface)
    endif()

    add_library(HoroXROpenXR STATIC runtime/xr/openxr/OpenXRNativeSession.cpp runtime/xr/openxr/OpenXRNativePreparation.cpp
        runtime/xr/openxr/OpenXRNativeRetirement.cpp
        runtime/xr/openxr/OpenXRNativeCensus.cpp
        runtime/xr/openxr/OpenXRLightEstimation.cpp
        runtime/xr/openxr/OpenXRSpatialAnchors.cpp
        runtime/xr/openxr/OpenXRSpatialAnchorStore.cpp
        runtime/xr/openxr/OpenXRPlaneSnapshot.cpp
        runtime/xr/openxr/OpenXRPlaneCapture.cpp
        runtime/xr/openxr/OpenXRHandTracking.cpp
        runtime/xr/openxr/OpenXRActionBindings.cpp
        runtime/xr/openxr/OpenXRActionSampling.cpp
        runtime/xr/openxr/OpenXRActionPreparation.cpp
        runtime/xr/openxr/OpenXRHaptics.cpp
        runtime/xr/openxr/OpenXRTrackingActions.cpp
        runtime/xr/openxr/OpenXRTrackingSpaces.cpp
        runtime/xr/openxr/OpenXRPoseSampling.cpp
        runtime/xr/openxr/OpenXRSwapchain.cpp runtime/xr/openxr/OpenXRFrameCompositor.cpp
        runtime/xr/openxr/OpenXRFrameTelemetry.cpp
        runtime/xr/openxr/OpenXRSessionEvents.cpp)
    if(ANDROID)
        target_sources(HoroXROpenXR PRIVATE runtime/xr/openxr/OpenXRAndroidDiscovery.cpp)
    endif()
    if(TARGET HoroXRMetaQuestInternal)
        target_link_libraries(HoroXROpenXR PRIVATE HoroXRMetaQuestInternal)
    else()
        target_sources(HoroXROpenXR PRIVATE runtime/xr/openxr/OpenXRPassthroughUnavailable.cpp)
    endif()
    add_library(HoroEngine::XROpenXR ALIAS HoroXROpenXR)
    target_link_libraries(HoroXROpenXR PRIVATE HoroXROpenXRHostInterface)
    target_compile_features(HoroXROpenXR PRIVATE cxx_std_20)

    add_library(HoroXROpenXRAnchorSaveHost STATIC runtime/xr/openxr/OpenXRProtectedAnchorStore.cpp)
    target_link_libraries(HoroXROpenXRAnchorSaveHost PUBLIC HoroXROpenXRHostInterface HoroEngine::XRAnchorSaveIntegration
        PRIVATE HoroXROpenXR)
    target_compile_features(HoroXROpenXRAnchorSaveHost PRIVATE cxx_std_20)
endif()

add_library(HoroTerrainApi STATIC
        runtime/terrain/api/FoliageDefinition.cpp
        runtime/terrain/api/TerrainComposition.cpp
        runtime/terrain/api/TerrainDescriptor.cpp
        runtime/terrain/api/TerrainErrors.cpp
        runtime/terrain/api/TerrainFoliageRegistry.cpp
        runtime/terrain/api/TerrainIdentity.cpp
        runtime/terrain/api/TerrainMaterial.cpp
)
add_library(HoroEngine::TerrainApi ALIAS HoroTerrainApi)
target_compile_features(HoroTerrainApi PUBLIC cxx_std_20)
target_link_libraries(HoroTerrainApi PUBLIC HoroEngine::Foundation)

add_library(HoroTerrainImport STATIC
        runtime/terrain/import/FoliageAuthoringSource.cpp
        runtime/terrain/import/FoliageTypeSource.cpp
        runtime/terrain/import/TerrainAuthoringSourceCodec.cpp
        runtime/terrain/import/TerrainPngDecoder.cpp
        runtime/terrain/import/TerrainSourceErrors.cpp
        runtime/terrain/import/TerrainSourceImport.cpp
)
add_library(HoroEngine::TerrainImport ALIAS HoroTerrainImport)
target_compile_features(HoroTerrainImport PUBLIC cxx_std_20)
target_include_directories(HoroTerrainImport PRIVATE ${PROJECT_SOURCE_DIR}/vendor/stb)
target_link_libraries(HoroTerrainImport PUBLIC HoroEngine::TerrainApi HoroEngine::Assets)
# Editor-owned terrain authoring remains usable from GUI, CLI and MCP hosts without presentation dependencies.
add_library(HoroTerrainAuthoring STATIC
        editor/terrain/TerrainAuthoringDocument.cpp
        editor/terrain/TerrainAuthoringDocumentState.cpp
)
add_library(HoroEngine::TerrainAuthoring ALIAS HoroTerrainAuthoring)
target_compile_features(HoroTerrainAuthoring PUBLIC cxx_std_20)
target_link_libraries(HoroTerrainAuthoring PUBLIC HoroEngine::TerrainImport)

add_library(HoroTerrainCook STATIC
        runtime/terrain/cook/TerrainPayloadManifest.cpp
        runtime/terrain/cook/TerrainPayloadManifestCodec.cpp
        runtime/terrain/cook/TerrainPayloadManifestValidation.cpp
        runtime/terrain/cook/FoliageClusterCook.cpp
        runtime/terrain/cook/FoliageClusterCookOwner.cpp
        runtime/terrain/cook/FoliagePlacementCook.cpp
        runtime/terrain/cook/TerrainSourceArtifacts.cpp
        runtime/terrain/cook/TerrainSourceArtifactValidation.cpp
        runtime/terrain/cook/TerrainTileCook.cpp
        runtime/terrain/cook/TerrainTileCookCodec.cpp
        runtime/terrain/cook/TerrainTileCookErrors.cpp
)
add_library(HoroEngine::TerrainCook ALIAS HoroTerrainCook)
target_compile_features(HoroTerrainCook PUBLIC cxx_std_20)
target_link_libraries(HoroTerrainCook PUBLIC HoroEngine::TerrainImport)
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
target_link_libraries(HoroTerrainAuthoringApplication PUBLIC HoroEngine::Assets HoroEngine::TerrainImport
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

add_library(HoroNavigationNull STATIC
        runtime/navigation/backends/null/NullProvider.cpp
)
add_library(HoroEngine::NavigationNull ALIAS HoroNavigationNull)
target_compile_features(HoroNavigationNull PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationNull PUBLIC HoroEngine::NavigationApi)

add_library(HoroNavigationRecastDetour STATIC)
add_library(HoroEngine::NavigationRecastDetour ALIAS HoroNavigationRecastDetour)
target_compile_features(HoroNavigationRecastDetour PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationRecastDetour PUBLIC HoroEngine::NavigationApi)
if(HORO_BUILD_NAVIGATION_RECAST_DETOUR)
    target_sources(HoroNavigationRecastDetour PRIVATE
            runtime/navigation/backends/recast_detour/RecastDetourAuthoredTraversal.cpp
            runtime/navigation/backends/recast_detour/RecastDetourProvider.cpp
            runtime/navigation/backends/recast_detour/RecastDetourCookedTileJoin.cpp
            runtime/navigation/backends/recast_detour/RecastDetourProviderEndpoint.cpp
            runtime/navigation/backends/recast_detour/RecastDetourProviderInternal.h
            runtime/navigation/backends/recast_detour/RecastDetourProviderQueries.cpp
            runtime/navigation/backends/recast_detour/RecastDetourProviderQueriesInternal.h
            runtime/navigation/backends/recast_detour/RecastDetourProviderPath.cpp
            runtime/navigation/backends/recast_detour/RecastDetourProviderSpatialQueries.cpp
            runtime/navigation/backends/recast_detour/RecastDetourProviderSpatialQueryResults.cpp
            runtime/navigation/backends/recast_detour/RecastDetourMeshBuilder.cpp
            runtime/navigation/backends/recast_detour/RecastDetourMeshBuilderInternal.h
            runtime/navigation/backends/recast_detour/RecastDetourMeshBuilderPreparation.cpp
            runtime/navigation/backends/recast_detour/RecastDetourMeshBuilderPipeline.cpp
            runtime/navigation/backends/recast_detour/RecastDetourMeshBuilderTranslation.cpp
            runtime/navigation/backends/recast_detour/RecastDetourProviderValidation.h
    )
    target_compile_definitions(HoroNavigationRecastDetour PRIVATE DT_POLYREF64 RC_DISABLE_ASSERTS)
    target_include_directories(HoroNavigationRecastDetour PRIVATE
            ${HORO_RECAST_NAVIGATION_SOURCE_DIR}/Detour/Include
            ${HORO_RECAST_NAVIGATION_SOURCE_DIR}/Recast/Include
    )
    target_link_libraries(HoroNavigationRecastDetour PRIVATE HoroThirdPartyDetour HoroThirdPartyRecast)
else()
    target_sources(HoroNavigationRecastDetour PRIVATE
            runtime/navigation/backends/recast_detour/RecastDetourProviderOmitted.cpp
    )
endif()

add_library(HoroNavigationCrowdGeometryInternal STATIC
        runtime/navigation/backends/crowd_geometry/NavigationCrowdGeometry.cpp)
target_compile_features(HoroNavigationCrowdGeometryInternal PUBLIC cxx_std_20)
target_include_directories(HoroNavigationCrowdGeometryInternal PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/runtime/navigation/backends/crowd_geometry)
target_link_libraries(HoroNavigationCrowdGeometryInternal PUBLIC HoroEngine::NavigationRuntime)

add_library(HoroNavigationCrowdDeterministic STATIC
        runtime/navigation/backends/deterministic/DeterministicCrowdProvider.cpp)
add_library(HoroEngine::NavigationCrowdDeterministic ALIAS HoroNavigationCrowdDeterministic)
target_compile_features(HoroNavigationCrowdDeterministic PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationCrowdDeterministic PUBLIC HoroEngine::NavigationRuntime PRIVATE HoroNavigationCrowdGeometryInternal)

add_library(HoroNavigationCrowdDetour STATIC)
add_library(HoroEngine::NavigationCrowdDetour ALIAS HoroNavigationCrowdDetour)
target_compile_features(HoroNavigationCrowdDetour PUBLIC cxx_std_20)
target_link_libraries(HoroNavigationCrowdDetour PUBLIC HoroEngine::NavigationRuntime)
if(HORO_BUILD_NAVIGATION_RECAST_DETOUR)
    target_sources(HoroNavigationCrowdDetour PRIVATE
            runtime/navigation/backends/recast_detour/RecastDetourCrowdProvider.cpp
    )
    target_compile_definitions(HoroNavigationCrowdDetour PRIVATE DT_POLYREF64 RC_DISABLE_ASSERTS)
    target_include_directories(HoroNavigationCrowdDetour PRIVATE
            ${HORO_RECAST_NAVIGATION_SOURCE_DIR}/DetourCrowd/Include
            ${HORO_RECAST_NAVIGATION_SOURCE_DIR}/Detour/Include
    )
    target_link_libraries(HoroNavigationCrowdDetour PRIVATE HoroThirdPartyDetourCrowd HoroNavigationCrowdGeometryInternal)
else()
    target_sources(HoroNavigationCrowdDetour PRIVATE
            runtime/navigation/backends/recast_detour/RecastDetourCrowdOmitted.cpp
    )
endif()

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
        runtime/world_streaming/OriginRebaseTransactionErrors.cpp
        runtime/world_streaming/OriginShiftPolicy.cpp
        runtime/world_streaming/OriginShiftPolicyErrors.cpp
        runtime/world_streaming/RuntimeEntityCellExitOperation.cpp
        runtime/world_streaming/WorldEntityReferenceFixup.cpp
        runtime/world_streaming/CookedWorldIndexManifest.cpp
        runtime/world_streaming/FallbackStreamingProvider.cpp
        runtime/world_streaming/StreamingBudgetModel.cpp
        runtime/world_streaming/StreamingFeatureBudgetPolicy.cpp
        runtime/world_streaming/StreamingFeatureBudgetReservations.cpp
        runtime/world_streaming/StreamingFeatureBudgetErrors.cpp
        runtime/world_streaming/SharedAssetResidency.cpp
        runtime/world_streaming/SharedAssetResidencyErrors.cpp
        runtime/world_streaming/StreamingCellOperation.cpp
        runtime/world_streaming/StreamingCellCandidate.cpp
        runtime/world_streaming/StreamingCellArtifact.cpp
        runtime/world_streaming/StreamingCellAssetRequest.cpp
        runtime/world_streaming/WorldPackageChunkAssignment.cpp
        runtime/world_streaming/WorldPackageChunkErrors.cpp
        runtime/world_streaming/StreamingOwnerFrameBudget.cpp
        runtime/world_streaming/StreamingCellActivation.cpp
        runtime/world_streaming/StreamingCellDirection.cpp
        runtime/world_streaming/StreamingCellStability.cpp
        runtime/world_streaming/StreamingFailurePolicy.cpp
        runtime/world_streaming/StreamingFailurePolicyErrors.cpp
        runtime/world_streaming/StreamingCellState.cpp
        runtime/world_streaming/StreamingSchedulerAdmission.cpp
        runtime/world_streaming/StreamingConcurrencyErrors.cpp
        runtime/world_streaming/WorldDependencyPlan.cpp
        runtime/world_streaming/WorldAuthoringContract.cpp
        runtime/world_streaming/StreamingDesiredState.cpp
        runtime/world_streaming/StreamingDesiredStateReduction.cpp
        runtime/world_streaming/StreamingPriorityPolicy.cpp
        runtime/world_streaming/StreamingEvictionPolicy.cpp
        runtime/world_streaming/StreamingEvictionPolicyErrors.cpp
        runtime/world_streaming/StreamingFairQueue.cpp
        runtime/world_streaming/StreamingFairQueueErrors.cpp
        runtime/world_streaming/StreamingSourcePlanner.cpp
        runtime/world_streaming/StreamingSourceRegistration.cpp
        runtime/world_streaming/StreamingSourcePlannerGeometry.cpp
        runtime/world_streaming/StreamingTravelReadiness.cpp
        runtime/world_streaming/StreamingSourceDescriptor.cpp
        runtime/world_streaming/StreamingSourcePrefetch.cpp
        runtime/world_streaming/StreamingSourceRange.cpp
        runtime/world_streaming/WorldCellQuantization.cpp
        runtime/world_streaming/WorldPartitionDescriptor.cpp
        runtime/world_streaming/WorldLayerFiltering.cpp
        runtime/world_streaming/WorldLayerOwnershipModel.cpp
        runtime/world_streaming/WorldLayerState.cpp
        runtime/world_streaming/WorldObjectOwnership.cpp
        runtime/world_streaming/WorldPartitionCapabilityProfile.cpp
        runtime/world_streaming/WorldPartitionRegistry.cpp
        runtime/world_streaming/WorldSpatialAssignment.cpp
        runtime/world_streaming/WorldSpatialObjectDescriptor.cpp
        runtime/world_streaming/WorldSpanningObjectPlan.cpp
        runtime/world_streaming/WorldStreamingRuntimeComposition.cpp
        runtime/world_streaming/WorldStreamingDiagnosticSnapshot.cpp
        runtime/world_streaming/WorldStreamingMetricErrors.cpp
        runtime/world_streaming/WorldStreamingMetrics.cpp
        runtime/world_streaming/WorldStreamingTraceErrors.cpp
        runtime/world_streaming/WorldStreamingTrace.cpp
        runtime/world_streaming/WorldStreamingErrors.cpp
        runtime/world_streaming/WorldStreamingLifecycleErrors.cpp
        runtime/world_streaming/WorldStreamingIdentity.cpp
)
add_library(HoroEngine::WorldStreaming ALIAS HoroWorldStreaming)
target_compile_features(HoroWorldStreaming PUBLIC cxx_std_20)
target_link_libraries(HoroWorldStreaming PUBLIC HoroEngine::Foundation HoroEngine::Assets PRIVATE utf8proc)

# Scene owns CoreEcs baseline semantics; this host-composed seam leaves streaming policy and ECS targets independent.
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
target_link_libraries(HoroSceneCellPayload PUBLIC HoroEngine::RuntimeScene HoroEngine::WorldStreaming)

# Offline tooling composition above the three independent semantic, format and durable owners.
# This target is deliberately non-installed; applications explicitly supply source, release and I/O authority.
add_library(HoroWorldCookIntegration STATIC
        world_cook/WorldCookEncoding.cpp
        world_cook/WorldCookInventory.cpp
        world_cook/WorldCookValidation.cpp
        world_cook/WorldCookPublication.cpp)
add_library(HoroEngine::WorldCookIntegration ALIAS HoroWorldCookIntegration)
target_compile_features(HoroWorldCookIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroWorldCookIntegration PUBLIC HoroEngine::SceneCellPayload HoroEngine::WorldStreaming HoroEngine::Assets
    HoroEngine::NavigationCellContent)

# Narrow non-installed wire helper: neither a repository-wide include root nor a public API.
add_library(HoroJsonEncodingInternal INTERFACE)
target_include_directories(HoroJsonEncodingInternal INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/foundation/json>)
target_link_libraries(HoroJsonEncodingInternal INTERFACE nlohmann_json::nlohmann_json)

add_library(HoroPrefab STATIC
        runtime/prefab/PrefabMetrics.cpp
        runtime/prefab/CookedPrefab.cpp
        runtime/prefab/CookedPrefabCodec.cpp
        runtime/prefab/PrefabErrors.cpp
        runtime/prefab/PrefabIdentity.cpp
        runtime/prefab/PrefabLimits.cpp
)
add_library(HoroEngine::Prefab ALIAS HoroPrefab)
target_compile_features(HoroPrefab PUBLIC cxx_std_20)
target_link_libraries(HoroPrefab PUBLIC HoroEngine::Foundation HoroEngine::Assets HoroEngine::GameplayApi)
target_link_libraries(HoroPrefab PUBLIC HoroEngine::ProjectVersion)

# Explicit application bridge; generic Application/ProjectSettings never depend back on Prefab.
add_library(HoroPrefabProjectSettings STATIC application/project/PrefabProjectSettings.cpp)
add_library(HoroEngine::PrefabProjectSettings ALIAS HoroPrefabProjectSettings)
target_compile_features(HoroPrefabProjectSettings PUBLIC cxx_std_20)
target_link_libraries(HoroPrefabProjectSettings PUBLIC HoroEngine::Foundation HoroEngine::Assets HoroEngine::Prefab)

# Runtime-only integration: Scene remains independent from Prefab and source authoring.
add_library(HoroPrefabRuntime STATIC
        runtime/prefab/PrefabTemplateProvider.cpp
        runtime/prefab/PrefabTemplateLoading.cpp
        runtime/prefab/PrefabSpawnService.cpp
        runtime/prefab/PrefabSpawnState.h
)
add_library(HoroEngine::PrefabRuntime ALIAS HoroPrefabRuntime)
target_compile_features(HoroPrefabRuntime PUBLIC cxx_std_20)
target_link_libraries(HoroPrefabRuntime PUBLIC HoroEngine::Prefab HoroEngine::RuntimeScene)

# Inert source-model data; keeps Scene models independent from executable authoring services.
add_library(HoroPrefabOverrideModel INTERFACE)
add_library(HoroEngine::PrefabOverrideModel ALIAS HoroPrefabOverrideModel)
target_compile_features(HoroPrefabOverrideModel INTERFACE cxx_std_20)
target_link_libraries(HoroPrefabOverrideModel INTERFACE HoroEngine::Prefab HoroEngine::ProjectVersion)

add_library(HoroPrefabAuthoring STATIC
        runtime/prefab/PrefabAssetDependencyClosure.cpp
        runtime/prefab/PrefabDependencyGraph.cpp
        runtime/prefab/PrefabExpansionCache.cpp
        runtime/prefab/PrefabDiagnostics.cpp
        runtime/prefab/PrefabDebugSnapshot.cpp
        runtime/prefab/PrefabDocumentBehaviorComposition.cpp
        runtime/prefab/PrefabDocumentCanonical.cpp
        runtime/prefab/PrefabDocumentCanonicalInput.cpp
        runtime/prefab/PrefabDocumentOverrideLayers.cpp
        runtime/prefab/PrefabDocument.cpp
        runtime/prefab/PrefabDocumentSerialization.cpp
        runtime/prefab/PrefabSceneIdentityRemap.cpp
        runtime/prefab/PrefabSourceResolver.cpp
        runtime/prefab/PrefabSourceOverrideLayers.cpp
        runtime/prefab/PrefabSourcePreflight.cpp
        runtime/prefab/PrefabValueSnapshot.cpp
        runtime/prefab/PrefabTemplateCook.cpp
)
add_library(HoroEngine::PrefabAuthoring ALIAS HoroPrefabAuthoring)
target_compile_features(HoroPrefabAuthoring PUBLIC cxx_std_20)
target_include_directories(HoroPrefabAuthoring PRIVATE ${PROJECT_SOURCE_DIR}/src/foundation/json)
target_link_libraries(HoroPrefabAuthoring PUBLIC HoroEngine::Prefab HoroEngine::Application HoroEngine::PrefabOverrideModel
        PRIVATE nlohmann_json::nlohmann_json HoroJsonEncodingInternal)

# Load/cook bridge. RuntimeScene never depends on prefab source authoring or Editor.
horo_add_prefab_persistence_targets()
target_sources(HoroPrefabRuntime PRIVATE
    runtime/prefab/PrefabRuntimeProjection.cpp
    runtime/prefab/PrefabPreparedGroup.cpp
    runtime/prefab/PrefabCookedOverrides.cpp
    runtime/prefab/PreparedPrefabSpawn.cpp
)
target_sources(HoroPrefabAuthoring PRIVATE
    runtime/prefab/PrefabSourceValueOverrides.cpp
)

add_library(HoroPrefabSceneExpansion STATIC runtime/prefab/PrefabSceneExpansion.cpp)
add_library(HoroEngine::PrefabSceneExpansion ALIAS HoroPrefabSceneExpansion)
target_compile_features(HoroPrefabSceneExpansion PUBLIC cxx_std_20)
target_link_libraries(HoroPrefabSceneExpansion PUBLIC HoroEngine::PrefabAuthoring HoroEngine::RuntimeScene)

add_library(HoroInput STATIC
        runtime/input/InputAccessibility.cpp
        runtime/input/InputAccessibilityRouter.cpp
        runtime/input/InputAccessibilityProfile.cpp
        runtime/input/InputGyroscope.cpp
        runtime/input/RawInputCollector.cpp
        runtime/input/Input.cpp
        runtime/input/InputBindingCapture.cpp
        runtime/input/InputCollection.cpp
        runtime/input/InputPresentation.cpp
        runtime/input/InputErrors.cpp
)
add_library(HoroEngine::Input ALIAS HoroInput)
target_compile_features(HoroInput PUBLIC cxx_std_20)
target_include_directories(HoroInput PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(HoroInput PUBLIC HoroEngine::Foundation PRIVATE nlohmann_json::nlohmann_json)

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
target_link_libraries(HoroRuntimeUiInput PUBLIC HoroEngine::Input HoroEngine::RuntimeUi)

add_library(HoroRenderApi STATIC ${HORO_RENDER_API_SOURCES})
add_library(HoroEngine::RenderApi ALIAS HoroRenderApi)

target_compile_features(HoroRenderApi PUBLIC cxx_std_20)
target_include_directories(HoroRenderApi
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)
# This header-only codec contract is a compile dependency, not an SDK link dependency.
# Keep its non-installed headers private while exporting the neutral RenderApi archive.
target_include_directories(HoroRenderApi PRIVATE
        $<TARGET_PROPERTY:HoroFoundationJsonInternal,INTERFACE_INCLUDE_DIRECTORIES>)
add_dependencies(HoroRenderApi HoroFoundationJsonInternal)
target_link_libraries(HoroRenderApi PUBLIC HoroEngine::Foundation HoroEngine::VfxSimulationData HoroEngine::VisualAccessibility
        PRIVATE nlohmann_json::nlohmann_json)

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
        PUBLIC HoroEngine::RenderApi HoroShaderReflectionCookInternal
        PRIVATE HoroEngine::Platform
)

add_library(HoroShaderBuild STATIC application/render/ShaderBuildService.cpp)
add_library(HoroEngine::ShaderBuild ALIAS HoroShaderBuild)
target_compile_features(HoroShaderBuild PUBLIC cxx_std_20)
target_link_libraries(HoroShaderBuild PUBLIC HoroEngine::Foundation HoroEngine::RenderApi)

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
configure_file(runtime/renderer/color/assets/include/ColorOutputPackage.h
    "${HORO_COLOR_OUTPUT_PACKAGE_HEADERS}/ColorOutputPackage.h" COPYONLY)
configure_file(runtime/renderer/color/assets/include/ColorCreativeLookPackage.h
    "${HORO_COLOR_OUTPUT_PACKAGE_HEADERS}/ColorCreativeLookPackage.h" COPYONLY)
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


add_library(HoroRenderBackendRegistry STATIC ${HORO_RENDER_REGISTRY_SOURCES})
add_library(HoroEngine::RenderBackendRegistry ALIAS HoroRenderBackendRegistry)

target_compile_features(HoroRenderBackendRegistry PUBLIC cxx_std_20)
target_include_directories(HoroRenderBackendRegistry
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(HoroRenderBackendRegistry PUBLIC HoroEngine::RenderApi)

include("${PROJECT_SOURCE_DIR}/cmake/HoroAndroidPresentationTargets.cmake")
horo_add_android_presentation_targets()

# Dedicated non-installed external-allocation handoff; native source subclasses stay in
# selected backend adapters and no repository-wide source include root is exported.
add_library(HoroRenderExternalImagesInterface INTERFACE)
target_include_directories(HoroRenderExternalImagesInterface INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/external_images/include>")
target_link_libraries(HoroRenderExternalImagesInterface INTERFACE HoroEngine::RenderApi)

# Non-installed same-owner topology/binding surface; implementation remains in the existing frontend.
add_library(HoroRenderGraphTemplateInterface INTERFACE)
target_include_directories(HoroRenderGraphTemplateInterface INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/graph_template/include>")
target_link_libraries(HoroRenderGraphTemplateInterface INTERFACE HoroEngine::RenderApi)

add_library(HoroRenderFrontend STATIC
        runtime/renderer/frontend/BoundedRenderQueueCore.h
        runtime/renderer/frontend/RenderTransferErrorDescriptor.h
        runtime/renderer/frontend/RenderGraphResourceLeasePool.cpp
    runtime/renderer/frontend/RenderGraphUiLease.cpp
        runtime/renderer/frontend/RenderFrameInputInternal.cpp
        runtime/renderer/frontend/RenderFrameParallelExecution.cpp
        runtime/renderer/frontend/RenderFrameGraphResources.cpp
        runtime/renderer/frontend/RenderFrameMaterialExecution.cpp
        runtime/renderer/frontend/RenderFrameGuiComposition.cpp
        runtime/renderer/frontend/RenderMultiviewResources.cpp
        runtime/renderer/frontend/RenderGraphTransientResourcePool.cpp
        runtime/renderer/frontend/RenderParallelWorkInternal.cpp
        runtime/renderer/frontend/RenderParallelWorkErrors.cpp
        runtime/renderer/frontend/RenderFrontend.cpp
        runtime/renderer/frontend/RenderFrameGraphExecution.cpp
        runtime/renderer/frontend/RenderGraphTemplatePreparation.cpp
        runtime/renderer/frontend/RenderGraphTemplateBinding.cpp
        runtime/renderer/frontend/RenderSubmissionAllocator.cpp
        runtime/renderer/frontend/RenderFrontendVfx.cpp
        runtime/renderer/frontend/RenderFrontendVfxDraws.cpp
        runtime/renderer/frontend/RenderFrontendVfxResources.cpp
        runtime/renderer/frontend/LightCullingPreparation.cpp
        runtime/renderer/frontend/ExposureGpuPreparation.cpp
        runtime/renderer/frontend/NativeReconstructionPreparation.cpp
        runtime/renderer/frontend/NativeReconstructionViewHistory.cpp
        runtime/renderer/frontend/ImageProviderRegistry.cpp
        runtime/renderer/frontend/VfxPreparation.cpp
        runtime/renderer/frontend/VfxGpuInventoryLease.cpp
        runtime/renderer/frontend/VfxGpuPreparation.cpp
        runtime/renderer/frontend/VfxGpuStorage.cpp
        runtime/renderer/frontend/VfxGpuScheduling.cpp
        runtime/renderer/frontend/VfxGpuReceipts.cpp
        runtime/renderer/frontend/VfxGpuReadback.cpp
        runtime/renderer/frontend/VfxGpuStorage.h
        runtime/renderer/frontend/VfxGpuScheduling.h
        runtime/renderer/frontend/VfxGpuReadback.h
        runtime/renderer/frontend/VfxFrontendState.h
        runtime/renderer/frontend/LightFrameBufferPool.cpp
        runtime/renderer/frontend/UiPaintFrameBufferPool.cpp
        runtime/renderer/frontend/UiPaintProgram.cpp
        runtime/renderer/frontend/UiPaintProgramEvidence.cpp
        runtime/renderer/frontend/UiPaintProgramFrames.cpp
        runtime/renderer/frontend/UiPaintProgramGeometry.cpp
        runtime/renderer/frontend/UiPaintProgramGraph.cpp
        runtime/renderer/frontend/UiPaintProgramMasks.cpp
        runtime/renderer/frontend/UiPaintProgramPaint.cpp
        runtime/renderer/frontend/UiPaintProgramRoles.cpp
        runtime/renderer/frontend/RenderFrontendInspection.cpp
        runtime/renderer/frontend/RenderFrontendResourceAccess.cpp
        runtime/renderer/frontend/RenderFrontendExternalTextures.cpp
        runtime/renderer/frontend/RenderResourceExternalImages.cpp
        runtime/renderer/frontend/RenderFrontendResourceValidation.cpp
        runtime/renderer/frontend/RenderFrontendResources.cpp
        runtime/renderer/frontend/RenderFrontendShaderResources.cpp
        runtime/renderer/frontend/RenderFrontendErrors.cpp
        runtime/renderer/frontend/RenderMemoryBudget.cpp
        runtime/renderer/frontend/RenderMemoryBudgetErrors.cpp
        runtime/renderer/frontend/RenderReadback.cpp
        runtime/renderer/frontend/RenderReadbackErrors.cpp
        runtime/renderer/frontend/RenderUpload.cpp
        runtime/renderer/frontend/RenderUploadErrors.cpp
        runtime/renderer/frontend/RenderQuery.cpp
        runtime/renderer/frontend/RenderQueryErrors.cpp
        runtime/renderer/frontend/RenderResourceOperations.cpp
        runtime/renderer/frontend/RenderResourceRegistry.cpp
        runtime/renderer/frontend/RenderResourceRegistryOperations.cpp
        runtime/renderer/frontend/RenderResourceReservationGuard.cpp
        runtime/renderer/frontend/RenderResourceSubmissionPins.cpp
        runtime/renderer/frontend/UiRenderComposition.cpp
        runtime/renderer/frontend/UiPaintComposition.cpp
    runtime/renderer/frontend/UiPaintPreparation.cpp
        runtime/renderer/frontend/UiRenderSubmission.cpp
        runtime/renderer/frontend/UiRenderSubmissionRetention.cpp
        runtime/renderer/frontend/UiRenderTextureRealization.cpp
)
add_library(HoroEngine::RenderFrontend ALIAS HoroRenderFrontend)

# Backend-neutral proof only; native state and submission publication remain with the concrete backend.
add_library(HoroRenderGraphContentsInternal INTERFACE)
target_include_directories(HoroRenderGraphContentsInternal INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/graph_contents/include>")
target_link_libraries(HoroRenderGraphContentsInternal INTERFACE HoroEngine::RenderApi)

# Non-installed matching-backend adapter; expose only the existing typed resource access declaration.
set(_horo_frontend_access_root "${CMAKE_CURRENT_BINARY_DIR}/internal/render-frontend-access")
file(MAKE_DIRECTORY "${_horo_frontend_access_root}")
configure_file(runtime/renderer/frontend/RenderFrontendResourceAccess.h
    "${_horo_frontend_access_root}/RenderFrontendResourceAccess.h" COPYONLY)
add_library(HoroRenderFrontendResourceAccessInternal INTERFACE)
target_include_directories(HoroRenderFrontendResourceAccessInternal INTERFACE "${_horo_frontend_access_root}")
target_link_libraries(HoroRenderFrontendResourceAccessInternal INTERFACE HoroEngine::RenderFrontend)
target_link_libraries(HoroRenderFrontend PRIVATE HoroRenderExternalImagesInterface HoroRenderGraphTemplateInterface)

target_compile_features(HoroRenderFrontend PUBLIC cxx_std_20)
target_include_directories(HoroRenderFrontend
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(HoroRenderFrontend
        PUBLIC
        HoroEngine::RenderApi
        HoroEngine::RenderBackendRegistry
        HoroEngine::RuntimeUi
)

# Host-only bridge: Terrain value extraction does not depend on renderer lifecycle.
add_library(HoroTerrainRenderIntegration STATIC
        runtime/terrain/render/TerrainRenderSnapshot.cpp
        runtime/terrain/render/TerrainTileResourceOwner.cpp
)
add_library(HoroEngine::TerrainRenderIntegration ALIAS HoroTerrainRenderIntegration)
target_compile_features(HoroTerrainRenderIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroTerrainRenderIntegration PUBLIC
        HoroEngine::TerrainCook HoroEngine::TerrainRender HoroEngine::RenderFrontend HoroEngine::WorldStreaming)

add_library(HoroSceneRenderExtraction STATIC
    runtime/renderer/frontend/LightSceneExtraction.cpp
    runtime/renderer/frontend/RenderOriginScene.cpp)
add_library(HoroEngine::SceneRenderExtraction ALIAS HoroSceneRenderExtraction)
target_compile_features(HoroSceneRenderExtraction PUBLIC cxx_std_20)
target_link_libraries(HoroSceneRenderExtraction PUBLIC HoroEngine::RuntimeScene HoroEngine::RenderApi HoroEngine::WorldStreaming)

add_library(HoroSceneModel STATIC
        runtime/scene/PropertyBindingErrors.cpp
        runtime/scene/PropertyBindingRegistry.cpp
        runtime/scene/primitive/PrimitiveCatalog.cpp
        runtime/scene/primitive/PrimitiveMesh.cpp
        runtime/scene/primitive/PrimitiveMeshErrors.cpp
)
add_library(HoroEngine::SceneModel ALIAS HoroSceneModel)

target_compile_features(HoroSceneModel PUBLIC cxx_std_20)
target_include_directories(HoroSceneModel
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(HoroSceneModel
        PUBLIC HoroEngine::Foundation HoroEngine::GameplayApi HoroEngine::RenderApi HoroEngine::RuntimeUi HoroEngine::AudioApi
)

# CinematicModel is declared earlier for the runtime target graph, while its
# SceneModel dependency is defined in this block. Keep the public edge explicit
# after both targets exist.
target_link_libraries(HoroCinematicModel PUBLIC HoroEngine::SceneModel)

# RuntimeSceneDefinition exposes PrimitiveMeshDescriptor in its public scene
# contract, so the owning SceneModel dependency is part of the public edge.
target_link_libraries(HoroRuntimeScene PUBLIC HoroEngine::SceneModel HoroEngine::AudioApi HoroEngine::VfxApi)
target_link_libraries(HoroVfxApi PUBLIC HoroEngine::RenderApi)

add_library(HoroRenderNull STATIC
        runtime/renderer/modules/null/NullRenderBackend.cpp
        runtime/renderer/modules/null/NullGraphWorkloads.cpp
        runtime/renderer/modules/null/NullRenderBackendErrors.cpp
)
add_library(HoroEngine::RenderNull ALIAS HoroRenderNull)

target_compile_features(HoroRenderNull PUBLIC cxx_std_20)
target_include_directories(HoroRenderNull
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(HoroRenderNull
        PUBLIC
        HoroEngine::RenderApi
        HoroEngine::RenderBackendRegistry
)

if (HORO_BUILD_RENDER_OPENGL)
    # One-header host contract; never installed or exposed by RenderOpenGL.
    add_library(HoroOpenGLHostAdmissionInternal INTERFACE)
    target_compile_features(HoroOpenGLHostAdmissionInternal INTERFACE cxx_std_20)
    target_include_directories(HoroOpenGLHostAdmissionInternal INTERFACE
            ${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/opengl_host/include)

    add_library(HoroRenderOpenGL STATIC
            runtime/renderer/modules/opengl/OpenGLBackendModule.cpp
            runtime/renderer/modules/opengl/OpenGLCommandFunctions.cpp
            runtime/renderer/modules/opengl/OpenGLShaderRealization.cpp
            runtime/renderer/modules/opengl/OpenGLPipelineRealization.cpp
            runtime/renderer/modules/opengl/OpenGLMaterialExecution.cpp
            runtime/renderer/modules/opengl/OpenGLSamplerRealization.cpp
            runtime/renderer/modules/opengl/OpenGLContextAdmission.cpp
            runtime/renderer/modules/opengl/OpenGLExecutionState.cpp
        runtime/renderer/modules/opengl/OpenGLExecutionAdapter.cpp
        runtime/renderer/modules/opengl/OpenGLGraphWorkloads.cpp
        runtime/renderer/modules/opengl/OpenGLVfxGraphWorkloads.cpp
            runtime/renderer/modules/opengl/OpenGLRenderBackend.cpp
            runtime/renderer/modules/opengl/OpenGLRenderBackendErrors.cpp
            runtime/renderer/modules/opengl/OpenGLRenderBackendResources.inl
            runtime/renderer/modules/opengl/OpenGLRenderBackendGraph.inl
    )
    add_library(HoroEngine::RenderOpenGL ALIAS HoroRenderOpenGL)

    target_compile_features(HoroRenderOpenGL PUBLIC cxx_std_20)
    target_include_directories(HoroRenderOpenGL
            PUBLIC
            ${PROJECT_SOURCE_DIR}/include
    )
    target_compile_definitions(HoroRenderOpenGL PRIVATE GL_SILENCE_DEPRECATION)
    target_link_libraries(HoroRenderOpenGL
            PUBLIC
            HoroEngine::RenderBackendRegistry
            PRIVATE
            HoroThirdParty::Glad
            OpenGL::GL
    )
endif ()

if (HORO_BUILD_RENDER_METAL)
    add_library(HoroRenderMetal STATIC
            runtime/renderer/modules/metal/MetalCommandExecution.cpp
            runtime/renderer/modules/metal/MetalDeviceCapabilities.cpp
            runtime/renderer/modules/metal/MetalRenderBackend.cpp
            runtime/renderer/modules/metal/MetalRenderBackendErrors.cpp
            runtime/renderer/modules/metal/MetalResourceFormats.mm
            runtime/renderer/modules/metal/MetalResourcePolicy.cpp
            runtime/renderer/modules/metal/MetalResourceRuntime.mm
            runtime/renderer/modules/metal/MetalShaderResources.mm
        runtime/renderer/modules/metal/MetalMaterialGraph.mm
            runtime/renderer/modules/metal/MetalMaterialResources.mm
            runtime/renderer/modules/metal/MetalParallelRecording.mm
            runtime/renderer/modules/metal/MetalDeviceDiscovery.mm
            runtime/renderer/modules/metal/MetalDrawableAcquisition.mm
            runtime/renderer/modules/metal/MetalPresentationOutput.mm
            runtime/renderer/modules/metal/MetalSubmittedGraphQueue.mm
            runtime/renderer/modules/metal/MetalResourceGraphRuntime.mm
            runtime/renderer/modules/metal/MetalLightCullingKernel.mm
            runtime/renderer/modules/metal/ExposureGpuKernel.mm
            runtime/renderer/modules/metal/ExposureGpuJournal.mm
            runtime/renderer/modules/metal/ExposureGpuEncoding.mm
            runtime/renderer/modules/metal/MetalVfxGpuKernel.mm
            runtime/renderer/modules/metal/MetalVfxGpuPreparation.mm
            runtime/renderer/modules/metal/MetalVfxGpuJournal.mm
            runtime/renderer/modules/metal/MetalVfxGpuCompute.mm
            runtime/renderer/modules/metal/MetalVfxGpuDraw.mm
            runtime/renderer/modules/metal/MetalVfxGpuReadback.mm
            runtime/renderer/modules/metal/MetalSingleQueueSubmissions.mm
            runtime/renderer/modules/metal/MetalUiPaintKernel.mm
            runtime/renderer/modules/metal/MetalUiPaintUpload.mm
            runtime/renderer/modules/metal/MetalVfxFrameUpload.mm
            runtime/renderer/modules/metal/MetalVfxGraph.mm
            runtime/renderer/modules/metal/MetalUiPaintCommands.mm
            runtime/renderer/modules/metal/MetalLightFrameUpload.mm
            runtime/renderer/modules/metal/MetalRuntime.mm
    )
    add_library(HoroEngine::RenderMetal ALIAS HoroRenderMetal)

    target_compile_features(HoroRenderMetal PUBLIC cxx_std_20)
    target_compile_options(HoroRenderMetal PRIVATE -fobjc-arc)
    target_include_directories(HoroRenderMetal
            PUBLIC
            ${PROJECT_SOURCE_DIR}/include
    )
    target_link_libraries(HoroRenderMetal
            PUBLIC
            HoroEngine::RenderBackendRegistry
            PRIVATE
            "-framework Foundation"
            "-framework Metal"
            "-framework QuartzCore"
            "-framework CoreGraphics"
    )
endif ()

add_library(HoroRenderD3D12 STATIC
        runtime/renderer/modules/d3d12/D3D12Commands.cpp
        runtime/renderer/modules/d3d12/D3D12CommandAdmission.cpp
        runtime/renderer/modules/d3d12/D3D12NativeCommands.cpp
        runtime/renderer/modules/d3d12/D3D12NativeCommandPreparation.cpp
        runtime/renderer/modules/d3d12/D3D12NativeCommandSubmission.cpp
        runtime/renderer/modules/d3d12/D3D12NativeCommandBarriers.cpp
        runtime/renderer/modules/d3d12/D3D12Initialization.cpp
        runtime/renderer/modules/d3d12/D3D12NativeInitialization.cpp
        runtime/renderer/modules/d3d12/D3D12NativeResources.cpp
        runtime/renderer/modules/d3d12/D3D12ResourceMemory.cpp
        runtime/renderer/modules/d3d12/D3D12ResourceLifecycle.cpp
        runtime/renderer/modules/d3d12/D3D12ResourceTransfers.cpp
        runtime/renderer/modules/d3d12/D3D12ResourceViews.cpp
        runtime/renderer/modules/d3d12/D3D12ResourceConversions.cpp
)
add_library(HoroEngine::RenderD3D12 ALIAS HoroRenderD3D12)
target_compile_features(HoroRenderD3D12 PRIVATE cxx_std_20)
target_link_libraries(HoroRenderD3D12 PRIVATE HoroEngine::RenderApi)
if (WIN32)
    target_compile_definitions(HoroRenderD3D12 PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    target_link_libraries(HoroRenderD3D12 PRIVATE d3d12 dxgi ole32)
endif ()

# Tests receive only deliberate D3D12 startup/resource/command seams, never broad src visibility.
if (BUILD_TESTING)
    add_library(HoroRenderD3D12TestingInternal INTERFACE)
    set(_horo_d3d12_test_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/d3d12-testing")
    file(MAKE_DIRECTORY "${_horo_d3d12_test_headers}")
    foreach(_horo_d3d12_test_header IN ITEMS D3D12Initialization.h D3D12Resources.h D3D12NativeResources.h
            D3D12Commands.h D3D12CommandRuntime.h D3D12NativeCommands.h)
        configure_file("runtime/renderer/modules/d3d12/${_horo_d3d12_test_header}"
            "${_horo_d3d12_test_headers}/${_horo_d3d12_test_header}" COPYONLY)
    endforeach ()
    target_include_directories(HoroRenderD3D12TestingInternal INTERFACE "${_horo_d3d12_test_headers}")
    target_link_libraries(HoroRenderD3D12TestingInternal INTERFACE HoroEngine::RenderD3D12 HoroEngine::RenderApi)
endif ()

if (HORO_BUILD_RENDER_VULKAN)
    # Concrete hosts receive only deliberate native seams, never repository-wide src visibility.
    add_library(HoroRenderVulkanHostInterface INTERFACE)
    set(_horo_vulkan_host_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/vulkan-host")
    file(MAKE_DIRECTORY "${_horo_vulkan_host_headers}")
    foreach(_horo_vulkan_host_header IN ITEMS VulkanBackendModule.h VulkanRenderBackendErrors.h VulkanEditorGraphicsBridge.h
            VulkanHostGraphicsRequirements.h)
        configure_file("runtime/renderer/modules/vulkan/${_horo_vulkan_host_header}"
            "${_horo_vulkan_host_headers}/${_horo_vulkan_host_header}" COPYONLY)
    endforeach()
    target_include_directories(HoroRenderVulkanHostInterface INTERFACE "${_horo_vulkan_host_headers}")
    target_link_libraries(HoroRenderVulkanHostInterface INTERFACE HoroEngine::RenderApi Vulkan::Headers)
    if(HORO_BUILD_EDITOR_GUI)
        add_library(HoroSdlVulkanPresentationInternal STATIC
            editor/renderer/vulkan/SdlVulkanPresentationPort.cpp)
        target_compile_features(HoroSdlVulkanPresentationInternal PRIVATE cxx_std_20)
        target_include_directories(HoroSdlVulkanPresentationInternal INTERFACE
            "${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/vulkan")
        target_link_libraries(HoroSdlVulkanPresentationInternal PUBLIC HoroRenderVulkanHostInterface
            PRIVATE HoroEngine::RenderVulkan ${HORO_SDL3_TARGET})
    endif()
    add_library(HoroRenderVulkanExternalImagesInterface INTERFACE)
    target_include_directories(HoroRenderVulkanExternalImagesInterface INTERFACE
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/vulkan_external/include>")
    target_link_libraries(HoroRenderVulkanExternalImagesInterface INTERFACE HoroRenderExternalImagesInterface Vulkan::Headers)
    add_library(HoroRenderVulkan STATIC
            runtime/renderer/modules/vulkan/VulkanAdapterDiscovery.cpp
            runtime/renderer/modules/vulkan/VulkanBackendModule.cpp
            runtime/renderer/modules/vulkan/VulkanNativeIdentity.cpp
            runtime/renderer/modules/vulkan/VulkanPresentationRuntime.cpp
            runtime/renderer/modules/vulkan/VulkanNativeRuntime.cpp
            runtime/renderer/modules/vulkan/VulkanResourceConversions.cpp
            runtime/renderer/modules/vulkan/VulkanResourceRuntime.cpp
            runtime/renderer/modules/vulkan/VulkanShaderRuntime.cpp
            runtime/renderer/modules/vulkan/VulkanVfxGpuCommands.cpp
            runtime/renderer/modules/vulkan/VulkanVfxGpuDraw.cpp
            runtime/renderer/modules/vulkan/VulkanVfxGpuGraphDelegation.cpp
            runtime/renderer/modules/vulkan/VulkanVfxGpuHandoff.cpp
            runtime/renderer/modules/vulkan/VulkanVfxGpuPrograms.cpp
            runtime/renderer/modules/vulkan/VulkanVfxGpuReadback.cpp
            runtime/renderer/modules/vulkan/VulkanVfxGpuRuntime.cpp
            runtime/renderer/modules/vulkan/VulkanVfxGpuSimulation.cpp
            runtime/renderer/modules/vulkan/VulkanPipelineResources.cpp
            runtime/renderer/modules/vulkan/VulkanMaterialResources.cpp
            runtime/renderer/modules/vulkan/VulkanCommandRuntime.cpp
            runtime/renderer/modules/vulkan/VulkanCommandSubmission.cpp
            runtime/renderer/modules/vulkan/VulkanCommandTiming.cpp
            runtime/renderer/modules/vulkan/VulkanGraphRuntime.cpp
        runtime/renderer/modules/vulkan/VulkanGuiPreparation.cpp
        runtime/renderer/modules/vulkan/VulkanGuiCommands.cpp
            runtime/renderer/modules/vulkan/VulkanGraphPreparation.cpp
            runtime/renderer/modules/vulkan/VulkanGraphCommands.cpp
            runtime/renderer/modules/vulkan/VulkanStereoCoverageRuntime.cpp
            runtime/renderer/modules/vulkan/VulkanReconstructionRuntime.cpp
            runtime/renderer/modules/vulkan/VulkanUiPaintKernel.cpp
            runtime/renderer/modules/vulkan/VulkanUiPaintCommands.cpp
            runtime/renderer/modules/vulkan/VulkanMaterialCommands.cpp
            runtime/renderer/modules/vulkan/VulkanMaterialGraph.cpp
            runtime/renderer/modules/vulkan/VulkanVfxCommands.cpp
            runtime/renderer/modules/vulkan/VulkanMultiviewEncoding.cpp
            runtime/renderer/modules/vulkan/VulkanMultiviewPreparation.cpp
            runtime/renderer/modules/vulkan/VulkanGraphBarriers.cpp
            runtime/renderer/modules/vulkan/VulkanRenderBackend.cpp
        runtime/renderer/modules/vulkan/VulkanBackendAdmission.cpp
        runtime/renderer/modules/vulkan/VulkanHostGraphicsRequirements.cpp
            runtime/renderer/modules/vulkan/VulkanRenderBackendErrors.cpp
    )
    add_library(HoroEngine::RenderVulkan ALIAS HoroRenderVulkan)

    target_compile_features(HoroRenderVulkan PUBLIC cxx_std_20)
    target_link_libraries(HoroRenderVulkan
            PUBLIC HoroEngine::RenderBackendRegistry
            PRIVATE Vulkan::Headers HoroRenderVulkanExternalImagesInterface HoroRenderVulkanHostInterface HoroRenderGraphContentsInternal
    )
endif ()

if (HORO_BUILD_XR_OPENXR AND HORO_BUILD_RENDER_VULKAN)
    add_library(HoroXROpenXRVulkanHostInterface INTERFACE)
    target_include_directories(HoroXROpenXRVulkanHostInterface INTERFACE
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/xr/openxr/vulkan/host>")
    target_compile_definitions(HoroXROpenXRVulkanHostInterface INTERFACE XR_USE_GRAPHICS_API_VULKAN)
    target_link_libraries(HoroXROpenXRVulkanHostInterface INTERFACE
        HoroXROpenXRHostInterface HoroRenderVulkanExternalImagesInterface HoroRenderVulkanHostInterface)
    add_library(HoroXROpenXRVulkan STATIC
        runtime/xr/openxr/vulkan/OpenXRVulkanSwapchain.cpp
        runtime/xr/openxr/vulkan/OpenXRMultiviewGraph.cpp
        runtime/xr/openxr/vulkan/OpenXRSelectedVulkanBinding.cpp)
    target_link_libraries(HoroXROpenXRVulkan PRIVATE HoroXROpenXRVulkanHostInterface
        HoroEngine::XROpenXR HoroEngine::RenderFrontend HoroEngine::RenderVulkan)
    target_compile_features(HoroXROpenXRVulkan PRIVATE cxx_std_20)
endif ()

add_library(HoroSceneSourceModel INTERFACE)
add_library(HoroEngine::SceneSourceModel ALIAS HoroSceneSourceModel)
target_compile_features(HoroSceneSourceModel INTERFACE cxx_std_20)
target_link_libraries(HoroSceneSourceModel INTERFACE
        HoroEngine::PrefabOverrideModel
        HoroEngine::Foundation
        HoroEngine::AnimationApi
        HoroEngine::AI
        HoroEngine::Prefab
        HoroEngine::RuntimeScene
)

add_library(HoroSceneSource STATIC
        scene/source/SceneSource.cpp
        scene/source/SceneSourceCommon.cpp
        scene/source/SceneSourceComponents.cpp
        scene/source/SceneSourceAnimation.cpp
        scene/source/SceneSourcePhysics.cpp
        scene/source/SceneSourceCharacter.cpp
        scene/source/SceneSourceCharacterParsing.cpp
        scene/source/SceneSourceComponentParsing.cpp
        scene/source/SceneSourceNavigationParsing.cpp
        scene/source/SceneSourceNavigationSourceParsing.cpp
        scene/source/SceneSourcePhysicsParsing.cpp
        scene/source/SceneSourceScene.cpp
        scene/source/SceneSourceGenerated.cpp
        scene/source/NavigationAgentJson.cpp
)
add_library(HoroEngine::SceneSource ALIAS HoroSceneSource)
target_compile_features(HoroSceneSource PUBLIC cxx_std_20)
target_link_libraries(HoroSceneSource
        PUBLIC HoroEngine::SceneSourceModel
        PRIVATE HoroFoundationJsonInternal nlohmann_json::nlohmann_json HoroJsonEncodingInternal HoroEngine::PrefabAuthoring
)
target_include_directories(HoroSceneSource PRIVATE
        $<TARGET_PROPERTY:HoroPhysicsReferenceValidationInternal,INTERFACE_INCLUDE_DIRECTORIES>)

# Non-installed, narrow codec bridge for existing Editor JSON adapters.
# Headless applications consume SceneSource, never these implementation headers.
add_library(HoroSceneSourceCodecInternal INTERFACE)
target_include_directories(HoroSceneSourceCodecInternal INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/scene/source>
        $<TARGET_PROPERTY:HoroPhysicsReferenceValidationInternal,INTERFACE_INCLUDE_DIRECTORIES>
)
target_link_libraries(HoroSceneSourceCodecInternal INTERFACE
        HoroEngine::SceneSource nlohmann_json::nlohmann_json HoroJsonEncodingInternal
)

# Shared headless conversion owner. Editor is a downstream snapshot adapter, not a cook dependency.
add_library(HoroSceneRuntimeConversion STATIC
        scene/source/PrefabComponentProjection.cpp
        scene/source/ScenePrefabCachedConversion.cpp
        scene/source/ScenePrefabValueProjection.cpp
        scene/source/SceneRuntimeConversion.cpp
        scene/source/ScenePrefabExpansionOwner.cpp)
add_library(HoroEngine::SceneRuntimeConversion ALIAS HoroSceneRuntimeConversion)
target_compile_features(HoroSceneRuntimeConversion PUBLIC cxx_std_20)
target_link_libraries(HoroSceneRuntimeConversion
        PUBLIC HoroEngine::SceneSource HoroEngine::PrefabSceneExpansion HoroEngine::RuntimeScene
        PRIVATE HoroSceneSourceCodecInternal nlohmann_json::nlohmann_json
)

add_library(HoroSceneCook STATIC scene/cook/CookedSceneDefinition.cpp)
add_library(HoroEngine::SceneCook ALIAS HoroSceneCook)
target_compile_features(HoroSceneCook PUBLIC cxx_std_20)
target_include_directories(HoroSceneCook PRIVATE ${PROJECT_SOURCE_DIR}/src/foundation/json)
target_link_libraries(HoroSceneCook PUBLIC HoroEngine::RuntimeScene
        PRIVATE HoroSceneSourceCodecInternal nlohmann_json::nlohmann_json)

# Non-installed exact-header contract shared by pure editor model, host services and GUI adapters.
add_library(HoroPrefabHierarchyInternal INTERFACE)
set(_horo_prefab_hierarchy_headers "${CMAKE_CURRENT_BINARY_DIR}/prefab_hierarchy_internal")
foreach(header IN ITEMS
        hierarchy/PrefabHierarchyProjection.h
        hierarchy/PrefabHierarchyCommand.h
        hierarchy/PrefabHierarchySources.h
        assets/PrefabCreation.h
        assets/PrefabAssetPreview.h)
    configure_file("editor/screens/workspace/prefab/${header}"
        "${_horo_prefab_hierarchy_headers}/editor/screens/workspace/prefab/${header}" COPYONLY)
endforeach()
target_include_directories(HoroPrefabHierarchyInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_prefab_hierarchy_headers}>")

add_library(HoroEditorModel STATIC
        editor/document/WorldStreamingPreview.cpp
        editor/document/WorldStreamingPreviewHost.cpp
        editor/document/WorldStreamingPreviewRuntime.cpp
        editor/document/WorldCompositionBrowser.cpp
        editor/document/PartitionedWorldSource.cpp
        editor/document/PartitionedWorldWorkspace.cpp
        editor/document/PartitionedWorldSourceAuthoring.cpp
        editor/document/WorldSourceValidation.cpp
        editor/document/WorldSourceGizmo.cpp
        editor/document/WorldLayerCommands.cpp
        editor/document/PartitionedWorldResidency.cpp
        editor/document/PartitionedWorldObjectInspection.cpp
        editor/screens/workspace/prefab/hierarchy/PrefabHierarchyProjection.cpp
        editor/screens/workspace/prefab/hierarchy/PrefabHierarchyCommand.cpp
        editor/data_bus/EditorDataBus.cpp
        editor/update/UpdateExperienceSession.cpp
        editor/document/SceneDocument.cpp
        editor/document/SceneDocumentTransaction.cpp
        editor/document/SceneDocumentTransactionCapture.cpp
        editor/document/InspectorBehaviorBinding.cpp
        editor/document/NavigationInspector.cpp
        editor/document/PhysicsInspector.cpp
        editor/document/ColliderEditing.cpp
        editor/document/ColliderGeometry.cpp
        editor/document/ColliderGeometryInternal.h
        editor/document/SceneDocumentTransactionErrors.cpp
        editor/navigation/NavigationDefinitionDocument.cpp
        editor/navigation/NavigationSettingsWorkflow.cpp
        editor/navigation/NavigationSettingsWorkflowHistory.cpp
        editor/document/SceneDocumentCommands.cpp
        editor/document/SceneDocumentObjectCommands.cpp
        editor/document/SceneDocumentHistoryCommands.cpp
        editor/document/SceneDocumentPrefabValueCommands.cpp
        editor/document/PrefabApplyPreparation.cpp
        editor/document/RuntimeSceneConversion.cpp
        editor/project_model/EditorModelErrors.cpp
        editor/project_model/EditorSelectionModel.cpp
        editor/project_model/EditorViewportCamera.cpp
        editor/project_model/EditorViewportModel.cpp
)
add_library(HoroEngine::EditorModel ALIAS HoroEditorModel)

target_compile_features(HoroEditorModel PUBLIC cxx_std_20)
target_include_directories(HoroEditorModel
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>
)
target_link_libraries(HoroEditorModel
        PUBLIC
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
        PRIVATE HoroEngine::AnimationApi nlohmann_json::nlohmann_json HoroSceneSourceCodecInternal HoroPrefabHierarchyInternal
)

# Application composition above immutable editor metadata and canonical Scene cook owners.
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
        HoroEngine::EditorModel HoroEngine::SceneCellPayload HoroEngine::WorldStreaming HoroEngine::NetworkApi
        HoroEngine::SceneRuntimeConversion HoroEngine::Foundation HoroEngine::Assets HoroEngine::ProjectReadFilesApi HoroEngine::ProjectMutationGuard)

# Shared viewport light preparation exposes only its explicit private header seam.
set(HORO_EDITOR_LIGHTING_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/editor_viewport_lighting_headers")
file(MAKE_DIRECTORY "${HORO_EDITOR_LIGHTING_HEADERS}")
configure_file(editor/renderer/EditorViewportLighting.h
    "${HORO_EDITOR_LIGHTING_HEADERS}/EditorViewportLighting.h" COPYONLY)
configure_file(editor/renderer/lighting/EditorViewportForwardLighting.h
    "${HORO_EDITOR_LIGHTING_HEADERS}/EditorViewportForwardLighting.h" COPYONLY)
configure_file(editor/renderer/EditorViewportMeshReadiness.h
    "${HORO_EDITOR_LIGHTING_HEADERS}/EditorViewportMeshReadiness.h" COPYONLY)

add_library(HoroEditorViewportLightingInternal STATIC
    editor/renderer/lighting/EditorViewportForwardLighting.cpp)
add_library(HoroEngine::EditorViewportLightingInternal ALIAS HoroEditorViewportLightingInternal)
target_compile_features(HoroEditorViewportLightingInternal PUBLIC cxx_std_20)
target_include_directories(HoroEditorViewportLightingInternal PUBLIC "${HORO_EDITOR_LIGHTING_HEADERS}")
target_link_libraries(HoroEditorViewportLightingInternal PUBLIC HoroEngine::RenderApi HoroEngine::EditorViewportResources)

add_library(HoroEditorViewportScene STATIC
        editor/renderer/EditorViewportScene.cpp
        editor/renderer/EditorViewportLightRevision.cpp
        editor/renderer/grid/EditorViewportGridGeometry.cpp
        editor/renderer/grid/ViewportOverlayTriangles.cpp
        editor/screens/workspace/panels/viewport/visualizers/light/LightVisualizerGeometry.cpp
)
add_library(HoroEngine::EditorViewportScene ALIAS HoroEditorViewportScene)

target_compile_features(HoroEditorViewportScene PUBLIC cxx_std_20)
target_include_directories(HoroEditorViewportScene
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>
)
target_link_libraries(HoroEditorViewportScene PUBLIC HoroEngine::EditorModel)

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
file(GENERATE OUTPUT "${HORO_EDITOR_VIEWPORT_COLOR_CONTRACT_HEADERS}/EditorViewportColorTypes.h"
        CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/EditorViewportColorTypes.h\"\n")
add_library(HoroEditorViewportColorContractInternal INTERFACE)
target_include_directories(HoroEditorViewportColorContractInternal INTERFACE "${HORO_EDITOR_VIEWPORT_COLOR_CONTRACT_HEADERS}")
target_link_libraries(HoroEditorViewportColorContractInternal INTERFACE HoroEngine::RenderApi)

set(HORO_EDITOR_VIEWPORT_COLOR_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/editor_viewport_color_headers")
file(MAKE_DIRECTORY "${HORO_EDITOR_VIEWPORT_COLOR_HEADERS}")
foreach(color_header EditorViewportColorPipeline EditorViewportColorGraph EditorViewportDisplayColor)
    file(GENERATE OUTPUT "${HORO_EDITOR_VIEWPORT_COLOR_HEADERS}/${color_header}.h"
        CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/${color_header}.h\"\n")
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
        editor/document/EditorXrSceneGeometry.cpp
        editor/document/EditorViewportPicking.cpp
        editor/screens/workspace/assets/AssetSceneDrop.cpp
)
add_library(HoroEngine::EditorRenderExtraction ALIAS HoroEditorRenderExtraction)
target_sources(HoroEditorRenderExtraction PRIVATE editor/xr/EditorSimulatorSceneSource.cpp)
target_link_libraries(HoroEditorRenderExtraction PRIVATE HoroEngine::XRApi)

# Explicit inbound document seam for extraction; no editor source root escapes.
set(HORO_EDITOR_DOCUMENT_INTERNAL_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/editor_document_internal_headers")
file(MAKE_DIRECTORY "${HORO_EDITOR_DOCUMENT_INTERNAL_HEADERS}/editor/document")
foreach(header SceneDocument.h RuntimeSceneConversion.h)
    configure_file("editor/document/${header}"
        "${HORO_EDITOR_DOCUMENT_INTERNAL_HEADERS}/editor/document/${header}" COPYONLY)
endforeach()
add_library(HoroEditorDocumentInternal INTERFACE)
target_compile_features(HoroEditorDocumentInternal INTERFACE cxx_std_20)
target_include_directories(HoroEditorDocumentInternal INTERFACE "${HORO_EDITOR_DOCUMENT_INTERNAL_HEADERS}")
target_link_libraries(HoroEditorDocumentInternal INTERFACE HoroEngine::EditorModel)
target_link_libraries(HoroEditorRenderExtraction PRIVATE HoroEditorDocumentInternal)

target_compile_features(HoroEditorRenderExtraction PUBLIC cxx_std_20)
target_include_directories(HoroEditorRenderExtraction
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>
)
target_link_libraries(HoroEditorRenderExtraction
        PUBLIC
        HoroEngine::SceneRenderExtraction
        HoroEngine::EditorModel
        HoroEngine::EditorViewportScene
)

# Only this typed Scene value seam reaches the application XR host; editor-private
# source roots and document/UI headers remain owned by render extraction.
set(HORO_EDITOR_XR_SCENE_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/editor_xr_scene_headers")
file(MAKE_DIRECTORY "${HORO_EDITOR_XR_SCENE_HEADERS}")
configure_file(editor/renderer/xr/EditorXrTrackingRoot.h "${HORO_EDITOR_XR_SCENE_HEADERS}/EditorXrTrackingRoot.h" COPYONLY)
configure_file(editor/renderer/xr/EditorXrSceneGeometry.h "${HORO_EDITOR_XR_SCENE_HEADERS}/EditorXrSceneGeometry.h" COPYONLY)
configure_file(editor/xr/EditorSimulatorSceneSource.h "${HORO_EDITOR_XR_SCENE_HEADERS}/EditorSimulatorSceneSource.h" COPYONLY)
add_library(HoroEditorXrSceneInternal INTERFACE)
target_include_directories(HoroEditorXrSceneInternal INTERFACE "${HORO_EDITOR_XR_SCENE_HEADERS}")
target_link_libraries(HoroEditorXrSceneInternal INTERFACE HoroEngine::EditorRenderExtraction)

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
            "-framework AppKit"
            "-framework Metal"
            "-framework QuartzCore"
    )
endif ()

# Explicit application-to-Editor ownership contract; never installed or exported to modules.
set(_horo_editor_play_host_headers "${CMAKE_CURRENT_BINARY_DIR}/editor_play_host_headers")
file(MAKE_DIRECTORY "${_horo_editor_play_host_headers}")
configure_file(editor/gameplay/EditorPlaySceneHost.h "${_horo_editor_play_host_headers}/EditorPlaySceneHost.h" COPYONLY)
file(GENERATE OUTPUT "${_horo_editor_play_host_headers}/EditorPlaySaveSession.h"
    CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/editor/gameplay/EditorPlaySaveSession.h\"\n")
file(GENERATE OUTPUT "${_horo_editor_play_host_headers}/EditorPlaySaveRetirement.h"
    CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/editor/gameplay/EditorPlaySaveRetirement.h\"\n")
add_library(HoroEditorPlaySceneHostInternal INTERFACE)
target_include_directories(HoroEditorPlaySceneHostInternal INTERFACE "$<BUILD_INTERFACE:${_horo_editor_play_host_headers}>")
target_link_libraries(HoroEditorPlaySceneHostInternal INTERFACE HoroEngine::RuntimeScene HoroEngine::GameplayRuntime
    HoroEngine::Runtime HoroEngine::GameplayModuleHost)

add_library(HoroPrefabDocumentSessionInternal INTERFACE)
set(_horo_prefab_document_headers "${CMAKE_CURRENT_BINARY_DIR}/prefab_document_internal")
configure_file(editor/screens/workspace/prefab/document/PrefabDocumentSession.h
    "${_horo_prefab_document_headers}/editor/screens/workspace/prefab/document/PrefabDocumentSession.h" COPYONLY)
target_include_directories(HoroPrefabDocumentSessionInternal INTERFACE "$<BUILD_INTERFACE:${_horo_prefab_document_headers}>")
target_link_libraries(HoroPrefabDocumentSessionInternal INTERFACE HoroEditorPlaySceneHostInternal)

# Explicit non-installed workspace-to-application Play composition, with no renderer/native API types.
set(_horo_editor_play_xr_headers "${CMAKE_CURRENT_BINARY_DIR}/editor_play_xr_headers")
file(MAKE_DIRECTORY "${_horo_editor_play_xr_headers}")
foreach(header EditorPlayState.h EditorPlayXrHost.h)
    configure_file("editor/gameplay/host/${header}" "${_horo_editor_play_xr_headers}/${header}" COPYONLY)
endforeach()
add_library(HoroEditorPlayXrHostInterface INTERFACE)
target_include_directories(HoroEditorPlayXrHostInterface INTERFACE "${_horo_editor_play_xr_headers}")
target_link_libraries(HoroEditorPlayXrHostInterface INTERFACE HoroEngine::Input HoroEngine::SceneIdentity)
target_compile_features(HoroEditorPlayXrHostInterface INTERFACE cxx_std_20)

# Simulator controls and copied presentation state stay usable without the GUI.
add_library(HoroEditorXRSimulatorModel STATIC editor/xr/EditorXRSimulatorModel.cpp)
add_library(HoroEngine::EditorXRSimulatorModel ALIAS HoroEditorXRSimulatorModel)
target_compile_features(HoroEditorXRSimulatorModel PUBLIC cxx_std_20)
target_link_libraries(HoroEditorXRSimulatorModel PUBLIC HoroEngine::XRSimulator)

add_library(HoroEditorLanguageProtocolInternal STATIC
        editor/language/LspLifecycle.cpp
        editor/language/LspProtocol.cpp)
target_include_directories(HoroEditorLanguageProtocolInternal PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/editor/language>)
target_link_libraries(HoroEditorLanguageProtocolInternal PUBLIC HoroEngine::Foundation HoroFoundationJsonInternal)

# Workspace clients share identities and snapshots without linking editor services.
add_library(HoroWorkspaceCommandContracts STATIC editor/EditorSurfaceIdentity.cpp)
add_library(HoroEngine::WorkspaceCommandContracts ALIAS HoroWorkspaceCommandContracts)
target_compile_features(HoroWorkspaceCommandContracts PUBLIC cxx_std_20)
target_link_libraries(HoroWorkspaceCommandContracts PUBLIC HoroEngine::Foundation)

add_library(HoroEditorServices STATIC
        editor/navigation/NavigationBakeWorkspace.cpp
        editor/document/WorkspaceReadSources.cpp
        editor/navigation/NavigationViewportSnapshot.cpp
        editor/screens/workspace/prefab/hierarchy/PrefabHierarchySources.cpp
        editor/screens/workspace/prefab/assets/PrefabCreation.cpp
        editor/screens/workspace/prefab/assets/PrefabCreationPublication.cpp
        editor/screens/workspace/prefab/assets/PrefabApplyTransaction.cpp
        editor/screens/workspace/prefab/document/PrefabDocumentSession.cpp
        editor/screens/workspace/prefab/document/PrefabDocumentPersistence.cpp
        editor/screens/workspace/prefab/document/PrefabDocumentStage.cpp
        editor/physics/ProjectCollisionSettingsStore.cpp
        editor/physics/project/ProjectCollisionTemplate.cpp
        editor/physics/project/CollisionIdentityGeneration.cpp
        editor/physics/CollisionProjectSettingsSession.cpp
        editor/physics/CollisionProjectSettingsCommands.cpp
        editor/physics/CollisionProjectSettingsErrors.cpp
        editor/physics/review/CollisionReferenceReview.cpp
        editor/physics/review/CollisionReviewFreshness.cpp
        editor/physics/review/CollisionSourceInventory.cpp
        editor/physics/review/NativeAssetRegistrySource.cpp
        editor/pcg/PCGDocumentErrors.cpp
        editor/pcg/PCGGraphAuthoring.cpp
        editor/pcg/PCGGraphDocument.cpp
        editor/pcg/PCGGraphDocumentService.cpp
        editor/pcg/PCGPreviewSession.cpp
        editor/document/DocumentRecoveryService.cpp
        editor/audio/AudioEditorDocument.cpp
        editor/audio/AudioComponentPreview.cpp
        editor/audio/MixerAssetDocument.cpp
        editor/animation/AnimationGraphDocument.cpp
        editor/animation/AnimationGraphDocumentBounds.cpp
        editor/ai/BlackboardSchemaDocument.cpp
        editor/audio/MixerDocumentCommands.cpp
        editor/CinematicPropertyBindings.cpp
        editor/EditorServiceErrors.cpp
        editor/data_bus/EditorEngineEventBridge.cpp
        editor/data_bus/EditorSurfaceEventContext.cpp
        editor/source_document/services/SourceFileOpenService.cpp
        editor/source_document/SourceDocumentService.cpp
        editor/source_document/services/SourceLanguageSession.cpp
        editor/language/LspConnection.cpp
        editor/language/LspDocumentSync.cpp
        editor/language/LspProcess.cpp
        editor/language/LspRequests.cpp
        editor/language/LspResultProjection.cpp
        editor/language/ProjectLanguageWorkspace.cpp
        editor/language/ClangdProvider.cpp
        editor/language/HoroScriptSyntax.cpp
        editor/source_editor/SourceSyntax.cpp
        editor/source_editor/HoroScriptModuleLanguage.cpp
        editor/source_editor/HoroScriptAuthoringConfig.cpp
        editor/proposals/ProposedChangeSet.cpp
        editor/proposals/ProposedChangeSetCodec.cpp
        editor/proposals/ProposedUnifiedPatch.cpp
        editor/proposals/WorkspaceEditPlan.cpp
        editor/proposals/ReviewDecisions.cpp
        editor/source_document/SourceDocumentChanges.cpp
        editor/source_document/SourceDocumentBatchDisk.cpp
        editor/source_document/services/SourceEditingCommands.cpp
        editor/source_document/SourceDocumentSave.cpp
        editor/source_document/SourceDocumentSnapshot.cpp
        editor/source_document/SourceDocumentText.cpp
        editor/SequenceDocument.cpp
        editor/ui/UiCanvasPreview.cpp
        editor/ui/UiInspectorDraft.cpp
        editor/ui/UiInspectorResources.cpp
        editor/ui/canvas/UiCanvasDocumentCommands.cpp
        editor/ui/canvas/UiCanvasDocument.cpp
        editor/ui/canvas/UiCanvasDocumentSerialization.cpp
        editor/document/SceneDocumentComparison.cpp
        editor/document/SceneDocumentPersistence.cpp
        editor/document/SceneDocumentPersistenceScene.cpp
        editor/document/SceneFileWatchService.cpp
        editor/screens/welcome/WelcomeController.cpp
        editor/screens/project_creation/ProjectCreationController.cpp
        editor/gameplay/ProjectGameplayRegistryReplication.cpp
        editor/gameplay/ProjectGameplayRegistry.cpp
        editor/gameplay/ProjectGameplayRegistrySave.cpp
        editor/gameplay/EditorPlaySessionController.cpp
        editor/gameplay/EditorPlaySessionControllerFixed.cpp
        editor/gameplay/EditorPlaySaveRetirement.cpp
        editor/screens/workspace/assets/browser/ContentBrowserModel.cpp
        editor/screens/workspace/prefab/assets/PrefabAssetPreview.cpp
        editor/screens/workspace/gameplay/GameplayBehaviorRequestValidation.cpp
        editor/modals/gameplay_behavior/GameplayBehaviorFilenameModalState.cpp
        editor/modals/build_release/BuildReleaseModalSession.cpp
        editor/project_model/ProjectCreationService.cpp
        editor/project_model/ProjectMigrationTransaction.cpp
        editor/project_model/ProjectOpenService.cpp
        editor/project_model/ProjectIntegrityValidatorService.cpp
        editor/project_model/RecentProjectInspectionService.cpp
        editor/project_model/ProjectMetadata.cpp
        editor/project_model/RendererAvailability.cpp
        editor/settings/EditorConfiguration.cpp
        editor/settings/ConfigurationSettingsSession.cpp
        editor/settings/PrefabProjectSettingsSession.cpp
        editor/settings/EditorSettingsService.cpp
        editor/navigation/NavigationProjectSettingsSession.cpp
        editor/settings/EditorSettingsStore.cpp
        editor/settings/EditorSettingsStoreSerialization.cpp
        editor/localization/LocalizationService.cpp
        editor/menu/EditorMenuModel.cpp
        editor/status_bar/EditorStatusBarModel.cpp
        editor/hierarchy/HierarchyModel.cpp
        editor/NotificationService.cpp
        editor/input/EditorInputActions.cpp
        editor/modals/EditorModalHost.cpp
        editor/screens/workspace/layout/WorkspaceLayout.cpp
        editor/screens/workspace/docking/WorkspacePanelHost.cpp
        editor/screens/workspace/layout/WorkspaceLayoutFileStore.cpp
        editor/screens/workspace/layout/WorkspaceLayoutPersistence.cpp
        editor/screens/workspace/layout/ActivityBarLayout.cpp
        editor/screens/workspace/layout/WorkspaceSplitterInteraction.cpp
)

add_library(HoroPCGSceneBake STATIC editor/pcg/PCGSceneBake.cpp)
add_library(HoroEngine::PCGSceneBake ALIAS HoroPCGSceneBake)
target_compile_features(HoroPCGSceneBake PUBLIC cxx_std_20)
target_link_libraries(HoroPCGSceneBake PUBLIC HoroEngine::PCGSceneAdapter HoroEngine::EditorServices HoroEngine::EditorModel)

target_sources(HoroEditorServices PRIVATE editor/screens/workspace/prefab/document/PrefabDocumentLayers.cpp)
add_library(HoroEngine::EditorServices ALIAS HoroEditorServices)
target_link_libraries(HoroEditorServices PUBLIC HoroEngine::ProjectSettings HoroEngine::NavigationBakeAutomation)
target_link_libraries(HoroEditorServices PUBLIC HoroEngine::PrefabProjectSettings HoroEngine::PlatformServicesAuthoring)
target_link_libraries(HoroEditorServices PUBLIC HoroEngine::AnimationGraphSourceCodec HoroEngine::AI)
target_link_libraries(HoroEditorServices PUBLIC HoroEngine::WorkspaceCommandContracts)

target_compile_features(HoroEditorServices PUBLIC cxx_std_20)
target_include_directories(HoroEditorServices
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>
        PRIVATE
        ${HORO_GENERATED_DIR}
)

target_link_libraries(HoroEditorServices
        PUBLIC
        HoroEditorPlayXrHostInterface
        HoroEngine::ProjectReadFilesApi
        HoroEngine::WorldBakeApplication
        HoroPrefabHierarchyInternal
        HoroPrefabDocumentSessionInternal
        HoroEngine::ProjectCollisionSettings
        HoroEngine::ProjectSurfaceSettings
        HoroEngine::SceneRuntimeConversion
        HoroEngine::SceneSource
        HoroEngine::ProjectMutationGuard
        HoroEngine::AudioFrontend
        HoroEngine::AudioApi
        HoroEngine::PCG
        HoroEngine::Assets
        HoroEngine::Foundation
        HoroEngine::HostErrors
        HoroEngine::CinematicRuntime
        HoroEngine::NetworkApi
        HoroEngine::NetworkDebuggerApplication
        HoroEngine::Application
        HoroEngine::Platform
        HoroEngine::RuntimeUi
        HoroEngine::EditorModel
        HoroEngine::GameplayLua
        HoroEngine::GameplayModuleHost
        HoroEngine::GameplayBuild
        HoroEngine::Input
        HoroEngine::ProjectMigrations
        PRIVATE
        HoroFoundationJsonInternal
        HoroEditorLanguageProtocolInternal
        HoroThirdParty::Lua
        HoroEngine::Security
        HoroEditorPlaySceneHostInternal
        HoroEngine::GameplayAccessibility
        HoroEngine::ProjectAssetRegistrySource
        HoroEngine::PlatformProjectReadFiles
        HoroSceneSourceCodecInternal
        nlohmann_json::nlohmann_json
)

if (TARGET HoroBuildInfo)
    add_dependencies(HoroEditorServices HoroBuildInfo)
endif ()

# Non-installed narrow inspector draft/command seam shared with GUI and contract tests.
add_library(HoroUiInspectorInternal INTERFACE)
target_include_directories(HoroUiInspectorInternal INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/editor/ui)
target_link_libraries(HoroUiInspectorInternal INTERFACE HoroEngine::EditorServices)

add_library(HoroEditorPresentationSurfaceInternal STATIC
        editor/renderer/surface/EditorPresentationSurface.cpp
)
target_compile_features(HoroEditorPresentationSurfaceInternal PUBLIC cxx_std_20)
# Deliberately non-installed host/test seam; no repository-wide source visibility.
target_include_directories(HoroEditorPresentationSurfaceInternal PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/surface)
target_link_libraries(HoroEditorPresentationSurfaceInternal PUBLIC HoroEngine::RenderApi)

if (HORO_BUILD_RENDER_OPENGL AND (HORO_BUILD_EDITOR_GUI OR HORO_ENABLE_GPU_SMOKE_TESTS))
    # Only the deliberately shared presentation contracts are visible across these
    # non-installed targets. Backend implementation headers remain private.
    set(opengl_presentation_internal_root "${CMAKE_CURRENT_BINARY_DIR}/internal/opengl-presentation")
    file(MAKE_DIRECTORY "${opengl_presentation_internal_root}")
    configure_file(runtime/renderer/modules/opengl/OpenGLBackendModule.h
            "${opengl_presentation_internal_root}/OpenGLBackendModule.h" COPYONLY)
    add_library(HoroOpenGLPresentationContractInternal INTERFACE)
    target_include_directories(HoroOpenGLPresentationContractInternal INTERFACE "${opengl_presentation_internal_root}")
    target_link_libraries(HoroOpenGLPresentationContractInternal INTERFACE HoroEngine::RenderBackendRegistry)

    set(sdl_presentation_internal_root "${CMAKE_CURRENT_BINARY_DIR}/internal/sdl-presentation")
    file(MAKE_DIRECTORY "${sdl_presentation_internal_root}")
    # Forward only this deliberate internal contract. Compiling the canonical
    # header keeps template coverage attached to its source, not a staged copy.
    file(GENERATE OUTPUT "${sdl_presentation_internal_root}/SdlOpenGLPresentationPort.h"
            CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/opengl/SdlOpenGLPresentationPort.h\"\n")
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
        PRIVATE HoroRenderFrontendResourceAccessInternal HoroRenderGraphTemplateInterface HoroEditorViewportColorInternal HoroColorOutputPackageInternal HoroEngine::RenderVulkan HoroThirdParty::ImGuiVulkan ${HORO_SDL3_TARGET})
    set(_horo_editor_vulkan_xr_headers "${CMAKE_CURRENT_BINARY_DIR}/editor_vulkan_xr_host_headers")
    file(MAKE_DIRECTORY "${_horo_editor_vulkan_xr_headers}")
    # Forward this deliberate internal contract so source and App consumers share
    # the canonical borrowed mirror value without copying its declaration.
    file(GENERATE OUTPUT "${_horo_editor_vulkan_xr_headers}/EditorVulkanXrViewportAccess.h"
        CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/editor/renderer/vulkan/host/EditorVulkanXrViewportAccess.h\"\n")
    configure_file(editor/renderer/vulkan/host/EditorVulkanXrMirrorProjection.h
        "${_horo_editor_vulkan_xr_headers}/EditorVulkanXrMirrorProjection.h" COPYONLY)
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
    # Non-installed, narrow observation seam; source IDs and framework hooks stay inside GUI composition/tests.
    add_library(HoroEditorControlMetadataInternal INTERFACE)
    target_include_directories(HoroEditorControlMetadataInternal INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/editor/accessibility")
    target_link_libraries(HoroEditorControlMetadataInternal INTERFACE HoroEngine::RuntimeUi)
    add_library(HoroGui STATIC
            editor/accessibility/EditorControlMetadata.cpp
            editor/xr/EditorXRSimulatorPanel.cpp
            editor/design_system/components/EditorUiComponents.cpp
            editor/design_system/components/EditorUiCustomResources.cpp
            editor/design_system/components/SequenceTimelineControl.cpp
            editor/design_system/icons/EditorIcons.cpp
            editor/design_system/components/EditorSnackbarHost.cpp
            editor/app/EditorTheme.cpp
            editor/app/EditorThemeLiveReload.cpp
            editor/menu/EditorMenuPlatform.cpp
            editor/status_bar/EditorStatusBar.cpp
            editor/modals/settings/SettingsModal.cpp
            editor/modals/settings/SettingsModalConfiguration.cpp
            editor/modals/settings/SettingsModalExtensions.cpp
            editor/modals/settings/SettingsModalFooter.cpp
            editor/modals/settings/SettingsModalLifecycle.cpp
            editor/modals/settings/SettingsModalCollision.cpp
            editor/modals/settings/SettingsModalCollisionCommands.cpp
            editor/modals/settings/SettingsModalCollisionDefinitions.cpp
            editor/modals/settings/SettingsModalCollisionFiltering.cpp
            editor/modals/settings/SettingsModalNavigation.cpp
            editor/modals/settings/SettingsModalMicrophoneMonitor.cpp
            editor/modals/settings/SettingsModalNavigationProject.cpp
            editor/modals/settings/SettingsModalNavigationPolicy.cpp
            editor/modals/settings/SettingsModalPrefab.cpp
            editor/modals/settings/SettingsModalUpdates.cpp
            editor/modals/settings/SettingsModalPluginDetails.cpp
            editor/modals/settings/SettingsModalPluginList.cpp
            editor/modals/settings/SettingsModalPluginShared.cpp
            editor/modals/settings/SettingsModalState.cpp
            editor/modals/asset_import/AssetImportModal.cpp
            editor/modals/asset_import/AssetImportModalLifecycle.cpp
            editor/modals/asset_import/AssetImportModalActions.cpp
            editor/modals/asset_import/AssetImportSourcePreview.cpp
            editor/modals/asset_import/AssetImportModalPresentation.cpp
            editor/modals/asset_import/AssetImportModalPresentationDetails.cpp
            editor/modals/play_topology/PlayTopologyModal.cpp
            editor/modals/save_load/SaveLoadManagerModal.cpp
            editor/modals/source_document/SourceDocumentCloseModal.cpp
            editor/modals/packages/PackageModal.cpp
            editor/modals/build_release/BuildReleaseModal.cpp
            editor/modals/build_release/BuildModal.cpp
            editor/modals/scene_compare/SceneConflictCompareModal.cpp
            editor/modals/gameplay_behavior/GameplayBehaviorFilenameModal.cpp
            editor/modals/prefab_creation/PrefabCreationModal.cpp
            editor/screens/welcome/WelcomeView.cpp
            editor/screens/welcome/WelcomeScreen.cpp
            editor/screens/project_creation/ProjectCreationView.cpp
            editor/screens/project_creation/ProjectCreationScreen.cpp
            editor/screens/project_loading/ProjectLoadingView.cpp
            editor/screens/project_loading/ProjectLoadingScreen.cpp
            editor/screens/workspace/prefab/workspace/EditorWorkspaceControllerPrefabs.cpp
            editor/screens/workspace/terrain/workspace/EditorWorkspaceControllerTerrain.cpp
            editor/screens/workspace/terrain/workspace/EditorWorkspaceViewTerrain.cpp
            editor/screens/workspace/terrain/brushes/TerrainSculptProducer.cpp
            editor/screens/workspace/terrain/viewport/TerrainViewportPicking.cpp
            editor/screens/workspace/terrain/assets/TerrainAssetFormat.cpp
            editor/screens/workspace/terrain/document/TerrainDocumentHost.cpp
            editor/screens/workspace/terrain/document/TerrainDocumentResources.cpp
            editor/screens/workspace/terrain/document/TerrainDocumentPublication.cpp
            editor/screens/workspace/terrain/document/TerrainDocumentTools.cpp
            editor/screens/workspace/terrain/brushes/TerrainPaintProducer.cpp
            editor/screens/workspace/terrain/TerrainBrushGeometry.cpp
            editor/screens/workspace/terrain/brushes/FoliagePaintProducer.cpp
            editor/screens/workspace/terrain/foliage/FoliagePaletteModel.cpp
            editor/screens/workspace/terrain/foliage/FoliageSelectionModel.cpp
            editor/screens/workspace/terrain/foliage/FoliagePaletteTab.cpp
            editor/screens/workspace/terrain/viewport/TerrainViewportProjection.cpp
            editor/screens/workspace/terrain/viewport/TerrainViewportToolGesture.cpp
            editor/screens/workspace/terrain/viewport/TerrainViewportToolControls.cpp
            editor/screens/workspace/terrain/workspace/EditorWorkspaceControllerTerrainTools.cpp
            editor/screens/workspace/terrain/workspace/EditorWorkspaceControllerTerrainCook.cpp
            editor/screens/workspace/terrain/workspace/EditorWorkspaceControllerTerrainAssets.cpp
            editor/screens/workspace/terrain/workspace/EditorWorkspaceScreenTerrain.cpp
            editor/screens/workspace/terrain/assets/TerrainAssetCreationModal.cpp
            editor/screens/workspace/terrain/viewport/TerrainViewportTool.cpp
            editor/screens/workspace/panels/viewport/sources/ViewportTerrainSource.cpp
            editor/screens/workspace/prefab/workspace/EditorWorkspaceControllerPrefabDocuments.cpp
            editor/screens/workspace/panels/hierarchy/prefab/HierarchyPrefabDragDrop.cpp
            editor/screens/workspace/panels/hierarchy/prefab/HierarchyPrefabContext.cpp
            editor/screens/workspace/panels/hierarchy/prefab/HierarchyPrefabRows.cpp
            editor/screens/workspace/panels/hierarchy/HierarchyEditSession.cpp
            editor/screens/workspace/panels/hierarchy/HierarchyPanel.cpp
            editor/screens/workspace/panels/inspector/edits/InspectorPrefabSelection.cpp
            editor/screens/workspace/panels/inspector/edits/InspectorEditSession.cpp
            editor/screens/workspace/panels/inspector/edits/InspectorCharacterEditSession.cpp
            editor/screens/workspace/panels/inspector/contributions/InspectorContributionView.cpp
            editor/screens/workspace/panels/inspector/contributions/InspectorContributionProjection.cpp
            editor/screens/workspace/panels/inspector/edits/InspectorAudioEditSession.cpp
            editor/screens/workspace/panels/inspector/InspectorPanel.cpp
            editor/screens/workspace/panels/inspector/component_fields/InspectorPanelComponentWidgets.cpp
            editor/screens/workspace/panels/inspector/physics/InspectorPanelCharacterWidgets.cpp
            editor/screens/workspace/panels/inspector/navigation/NavigationInspectorSession.cpp
            editor/screens/workspace/panels/inspector/navigation/InspectorPanelNavigation.cpp
            editor/screens/workspace/panels/inspector/physics/InspectorPanelPhysics.cpp
            editor/screens/workspace/panels/inspector/add_component/AddComponentRegistry.cpp
            editor/screens/workspace/panels/inspector/add_component/BuiltinAddComponentDefinitions.cpp
            editor/screens/workspace/panels/inspector/add_component/AddComponentMenu.cpp
            editor/screens/workspace/panels/inspector/physics/InspectorPanelPhysicsBody.cpp
            editor/screens/workspace/panels/inspector/physics/InspectorPanelPhysicsCollider.cpp
            editor/screens/workspace/panels/inspector/physics/InspectorPanelPhysicsConstraint.cpp
            editor/screens/workspace/panels/inspector/physics/editing/PhysicsInspectorSession.cpp
            editor/screens/workspace/panels/inspector/physics/editing/PhysicsInspectorWidgets.cpp
            editor/screens/workspace/panels/inspector/edits/InspectorAudioEditSession.cpp
            editor/screens/workspace/panels/inspector/component_fields/InspectorPanelAudioWidgets.cpp
            editor/screens/workspace/panels/input_mapping/InputMappingPanel.cpp
            editor/screens/workspace/panels/input_mapping/InputMappingAccessibility.cpp
            editor/screens/workspace/panels/input_mapping/InputGyroscopeEditor.cpp
            editor/screens/workspace/panels/accessibility/AccessibilityContrastPanel.cpp
            editor/screens/workspace/panels/game/GamePanel.cpp
            editor/screens/workspace/panels/game/GameAgentInspection.cpp
            editor/screens/workspace/panels/world_composition/WorldCompositionTab.cpp
            editor/screens/workspace/panels/viewport/ViewportPanel.cpp
            editor/screens/workspace/panels/viewport/ViewportPlayCaptions.cpp
            editor/screens/workspace/panels/viewport/sources/WorldSourceViewportTool.cpp
            editor/screens/workspace/panels/viewport/sources/WorldSourceShapeControls.cpp
            editor/screens/workspace/panels/viewport/ViewportOverlay.cpp
            editor/screens/workspace/panels/viewport/ViewportStreamingPreview.cpp
            editor/screens/workspace/panels/viewport/navigation/NavigationOverlayLayer.cpp
            editor/screens/workspace/panels/viewport/visualizers/light/LightMarkerLayer.cpp
        editor/screens/workspace/panels/viewport/gizmo/TransformGizmoController.cpp
        editor/screens/workspace/panels/viewport/gizmo/ColliderGizmoController.cpp
            editor/screens/workspace/panels/viewport/gizmo/TransformGizmoGeometry.cpp
            editor/screens/workspace/panels/viewport/gizmo/TransformGizmoMath.cpp
            editor/screens/workspace/panels/viewport/interaction/ViewportInteractionCapture.cpp
            editor/screens/workspace/panels/viewport/interaction/ViewportInteractionController.cpp
            editor/screens/workspace/panels/viewport/navigation/ViewportNavigationController.cpp
            editor/screens/workspace/docking/WorkspacePanelRegistry.cpp
            editor/navigation/NavigationTab.cpp
            editor/navigation/NavigationBakeCancelModal.cpp
            editor/screens/workspace/docking/DefaultWorkspacePanels.cpp
            editor/screens/workspace/panels/global_dock/GlobalDockPanel.cpp
            editor/screens/workspace/panels/global_dock/GlobalDockPaneChrome.cpp
            editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserGrid.cpp
            editor/screens/workspace/panels/global_dock/panes/asset_browser/commands/AssetBrowserActions.cpp
            editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserCards.cpp
            editor/screens/workspace/panels/global_dock/panes/asset_browser/commands/AssetBrowserDialogs.cpp
            editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserInteractionSession.cpp
            editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserPane.cpp
            editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserToolbar.cpp
            editor/screens/workspace/panels/global_dock/panes/audio/GlobalDockAudioPane.cpp
            editor/screens/workspace/panels/global_dock/panes/build_output/GlobalDockBuildOutputPane.cpp
            editor/screens/workspace/panels/global_dock/panes/build_output/GlobalDockBuildOutputPaneToolbar.cpp
            editor/screens/workspace/panels/global_dock/panes/console/GlobalDockConsolePane.cpp
            editor/screens/workspace/panels/global_dock/panes/mcp/GlobalDockMcpPane.cpp
            editor/screens/workspace/panels/global_dock/panes/network/GlobalDockNetworkPane.cpp
            editor/screens/workspace/panels/global_dock/panes/platform/PlatformDiagnosticsPane.cpp
            editor/screens/workspace/panels/global_dock/panes/operations/GlobalDockOperationsPane.cpp
            editor/screens/workspace/panels/global_dock/panes/performance/GlobalDockPerformancePane.cpp
            editor/screens/workspace/panels/global_dock/panes/physics/GlobalDockPhysicsPane.cpp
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
            editor/screens/workspace/source/EditorWorkspaceControllerSourcePersistence.cpp
            editor/screens/workspace/source/EditorSourcePresentation.cpp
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
            editor/screens/workspace/ai/queries/EditorWorkspaceEnvironmentQuery.cpp
            editor/screens/workspace/ai/queries/EditorWorkspaceEnvironmentQueryDocument.cpp
            editor/screens/workspace/ai/queries/EditorWorkspaceEnvironmentQueryExternal.cpp
            editor/screens/workspace/ai/queries/EditorWorkspaceEnvironmentQueryRecovery.cpp
            editor/screens/workspace/ai/decisions/EditorWorkspaceDecisionGraph.cpp
            editor/screens/workspace/ai/decisions/EditorWorkspaceDecisionGraphRecovery.cpp
            editor/screens/workspace/ai/decisions/EditorWorkspaceDecisionGraphConflict.cpp
            editor/screens/workspace/ai/decisions/graph/EditorWorkspaceViewDecisionGraph.cpp
            editor/screens/workspace/ai/decisions/graph/DecisionGraphCanvasModel.cpp
            editor/screens/workspace/ai/decisions/graph/DecisionGraphLayout.cpp
            editor/screens/workspace/ai/decisions/DecisionSaveJournal.cpp
            editor/screens/workspace/ai/decisions/panels/DecisionTreeSubtreeCatalog.cpp
            editor/screens/workspace/ai/decisions/graph/DecisionGraphCanvas.cpp
            editor/screens/workspace/ai/decisions/EditorWorkspaceUtilityGraph.cpp
            editor/screens/workspace/ai/blackboard/EditorWorkspaceControllerBlackboard.cpp
            editor/screens/workspace/ai/blackboard/EditorWorkspaceBlackboardRecovery.cpp
            editor/screens/workspace/pcg/EditorWorkspaceControllerPCG.cpp
            editor/screens/workspace/panels/inspector/ui_canvas/UiInspectorWidgets.cpp
            editor/screens/workspace/panels/inspector/ui_canvas/UiInspectorAuthoringWidgets.cpp
            editor/screens/workspace/panels/inspector/ui_canvas/UiCanvasInspectorPanel.cpp
            editor/screens/workspace/ui_canvas/EditorWorkspaceViewUiCanvas.cpp
            editor/screens/workspace/ui_canvas/EditorWorkspaceControllerUiCanvas.cpp
            editor/screens/workspace/world/EditorWorkspaceControllerWorldComposition.cpp
            editor/screens/workspace/world/EditorWorkspaceControllerWorldStreaming.cpp
            editor/screens/workspace/world/EditorWorkspaceControllerWorldBake.cpp
            editor/source_editor/SourceWidgetPlatform.cpp
            editor/source_editor/SourceWidgetDisplay.cpp
            editor/source_editor/SourceWidgetText.cpp
            editor/source_editor/SourceEditorSession.cpp
            editor/source_editor/SourceEditorTools.cpp
            editor/source_editor/SourceEditorWidget.cpp
            editor/source_editor/SourceReviewOverlay.cpp
            editor/source_editor/SourceReviewApplication.cpp
            editor/source_editor/SourceReviewHistory.cpp
            editor/source_editor/SourceSyntaxProjection.cpp
            editor/source_editor/SourceEditorTheme.cpp
            editor/screens/workspace/screen/EditorWorkspaceInputRouting.cpp
            editor/screens/workspace/pcg/EditorWorkspaceControllerPCGPreview.cpp
            editor/screens/workspace/pcg/preview/PCGPreviewSandbox.cpp
            editor/screens/workspace/pcg/preview/PCGPreviewView.cpp
            editor/screens/workspace/pcg/PCGWorkspace.cpp
            editor/screens/workspace/pcg/PCGEditorCatalog.cpp
            editor/screens/workspace/pcg/EditorWorkspaceViewPCG.cpp
            editor/pcg/PCGAuthoringInspector.cpp
            editor/screens/workspace/sequence/EditorWorkspaceViewSequence.cpp
            editor/screens/workspace/ai/blackboard/EditorWorkspaceViewBlackboard.cpp
            editor/screens/workspace/world/WorldLayerOutliner.cpp
            editor/modals/world_layer/CreateWorldLayerModal.cpp
            editor/modals/xr_setup/XrSetupModal.cpp
            editor/screens/workspace/EditorWorkspaceView.cpp
            editor/screens/workspace/extensions/ExtensionRecoveryView.cpp
            editor/screens/workspace/extensions/activity/ExtensionActivityView.cpp
            editor/screens/workspace/extensions/activity/ExtensionActivityPlot.cpp
            editor/screens/workspace/EditorWorkspaceScreen.cpp
            editor/screens/workspace/screen/EditorWorkspaceScreenXr.cpp
            editor/screens/workspace/screen/EditorWorkspaceScreenActions.cpp
            editor/screens/workspace/screen/EditorWorkspaceScreenComposition.cpp
            editor/screens/workspace/project_settings/EditorWorkspaceScreenProjectSettings.cpp
            editor/screens/workspace/project_settings/PlatformProjectSettingsOwner.cpp
            editor/screens/workspace/screen/EditorWorkspaceScreenLifecycle.cpp
            editor/screens/NavigationErrors.cpp
            editor/screens/GuiScreenHost.cpp
            editor/screens/GuiScreenFixedDispatch.cpp
        editor/screens/EditorPageFileStore.cpp
        editor/modals/extension_pages/EditorPageView.cpp
        editor/modals/extension_pages/EditorPageModal.cpp
        editor/modals/extension_pages/EditorPageThemeCapture.cpp
    )

    add_library(HoroEngine::Gui ALIAS HoroGui)
    target_link_libraries(HoroGui PUBLIC HoroEngine::Runtime)
    target_link_libraries(HoroGui PRIVATE HoroEngine::PlatformServices HoroEngine::DecisionCookHost
        HoroEngine::AISceneIntegration HoroEngine::AISightIntegration)
    target_link_libraries(HoroGui PUBLIC HoroEngine::EditorXRSimulatorModel)
    target_link_libraries(HoroGui PRIVATE HoroUiInspectorInternal)
    target_link_libraries(HoroGui PRIVATE HoroFoundationJsonInternal)
    target_link_libraries(HoroGui PRIVATE HoroEditorControlMetadataInternal)
    target_link_libraries(HoroGui PRIVATE HoroEngine::RuntimeUi)

    target_compile_features(HoroGui PUBLIC cxx_std_20)
    target_include_directories(HoroGui
            PUBLIC
            ${PROJECT_SOURCE_DIR}/include
            $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/src>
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
    target_link_libraries(HoroGui PUBLIC HoroEngine::TerrainAuthoringApplication)
    target_link_libraries(HoroGui PRIVATE HoroEngine::ProjectAssetImportApplication HoroEngine::TerrainAuthoring HoroEngine::PlayTopologyApplication HoroThirdParty::Zep)
# Existing workspace view-model consumers require the same unchanged Play-state declaration.
target_link_libraries(HoroGui PUBLIC HoroEditorPlayXrHostInterface)
    target_link_libraries(HoroGui
            PUBLIC
            HoroEngine::EditorServices
            HoroEngine::CinematicCameraRuntime
            HoroEngine::Foundation
            HoroThirdParty::ImGui
            PRIVATE
            HoroEngine::EditorRenderExtraction
            HoroEngine::VisualAccessibility
            HoroThirdParty::ImGuiNodeEditor
            nlohmann_json::nlohmann_json
    )

    if (APPLE)
        set(_HORO_EDITOR_MENU_MAC_SOURCE editor/menu/macos/EditorMenuPlatformMac.mm)
        set_source_files_properties(${_HORO_EDITOR_MENU_MAC_SOURCE} PROPERTIES
                LANGUAGE CXX
                COMPILE_OPTIONS "-x;objective-c++"
        )
        target_sources(HoroGui PRIVATE ${_HORO_EDITOR_MENU_MAC_SOURCE})
        target_link_libraries(HoroGui PRIVATE "-framework AppKit")
    endif ()
    target_link_libraries(HoroGui PRIVATE HoroEngine::PlatformDesktop)
    include("${PROJECT_SOURCE_DIR}/cmake/HoroEditorRuntimeConsole.cmake")
endif ()

add_library(HoroExtensions STATIC
        extensions/discovery/DiscoveryPaths.cpp
        extensions/discovery/DiscoveryPlan.cpp
        extensions/discovery/DiscoveryRootPolicy.cpp
        extensions/host/ExtensionManagerRecovery.cpp
        extensions/host/ExtensionManager.cpp
        extensions/host/ExtensionManagerRetirement.cpp
        extensions/host/ExtensionPlatformProviderCopy.cpp
        extensions/host/ExtensionRetirement.cpp
        extensions/host/EditorRegistrationRetirement.cpp
        extensions/host/ExtensionCapabilityAdmission.cpp
        extensions/host/EditorSurfaceContext.cpp
        extensions/host/EditorActivityAbiConversion.cpp
        extensions/host/EditorActivitySession.cpp
        extensions/host/EditorActivityAction.cpp
        extensions/host/EditorPageHost.cpp
        extensions/manifest/EditorViewportDefinition.cpp
        extensions/host/EditorViewportHost.cpp
        extensions/host/EditorViewportNativeSession.cpp
        extensions/host/EditorInspectorHost.cpp
        extensions/host/EditorInspectorNativeSession.cpp
        extensions/host/EditorInspectorAbiConversion.cpp
        extensions/host/EditorPageOperations.cpp
        extensions/host/EditorPageWork.cpp
        extensions/host/EditorPageAbiConversion.cpp
        extensions/host/EditorPageNativeOperations.cpp
        extensions/host/EditorPageNativeSession.cpp
        extensions/manifest/EditorPageDefinition.cpp
        extensions/manifest/EditorInspectorDefinition.cpp
        extensions/host/EditorSurfaceRegistry.cpp
        extensions/host/EditorSurfaceRegistryOperations.cpp
        extensions/host/EditorSurfaceRegistryRecovery.cpp
        extensions/host/EditorSurfaceRegistryPersistence.cpp
        extensions/host/EditorSurfaceRegistryInternal.h
        extensions/host/EditorCommandRegistry.cpp
        extensions/host/EditorThemeTokensInternal.h
        extensions/host/EditorThemeTokensValidation.cpp
        extensions/host/EditorThemeTokensColor.cpp
        extensions/host/EditorThemeTokensLayout.cpp
        extensions/host/EditorThemeTokensBehavior.cpp
        extensions/host/ExtensionActivationTransaction.cpp
        extensions/host/ExtensionModuleResolution.cpp
        extensions/host/ExtensionModuleSelection.cpp
        extensions/host/HeadlessExtensionHost.cpp
        extensions/host/ExtensionAbiValidation.cpp
        extensions/host/ExtensionAbiConformance.cpp
        extensions/registry/ApplicationCapabilityRegistry.cpp
        extensions/registry/ProcessObserverRegistry.cpp
        extensions/registry/BackendServiceRegistry.cpp
        extensions/registry/BackendOperationRegistry.cpp
        extensions/registry/BackendOperationRegistryInternal.h
        extensions/registry/BackendOperationValidation.h
        extensions/manifest/ExtensionManifestParser.cpp
        extensions/manifest/ExtensionManifestJson.cpp
        extensions/manifest/EditorSurfaceDescriptor.cpp
        extensions/manifest/EditorSvgIcon.cpp
    extensions/manifest/EditorUiForm.cpp
    extensions/manifest/EditorUiFormBuilder.cpp
    extensions/manifest/EditorUiComposition.cpp
    extensions/manifest/EditorUiPlot.cpp
    extensions/manifest/EditorUiFormRender.cpp
        extensions/manifest/ScriptExportDescriptor.cpp
        extensions/manifest/ScriptExportDescriptorInternal.h
        extensions/manifest/ScriptExportDescriptorValidationSupport.cpp
        extensions/manifest/ScriptExportDescriptorTypeValidation.cpp
        extensions/manifest/ScriptExportDescriptorFunctionValidation.cpp
        extensions/manifest/ScriptExportDescriptorCanonical.cpp
        extensions/manifest/ScriptExportDescriptorCompatibility.cpp
        extensions/script/ScriptValue.cpp
        extensions/script/ScriptValueValidation.cpp
        extensions/script/ScriptValueCodec.cpp
        extensions/script/ScriptValueCodecInternal.h
        extensions/script/ScriptValueWire.cpp
        extensions/script/ScriptInvocationInternal.cpp
        extensions/script/ScriptInvocationInternal.h
        extensions/script/ScriptInvocationRegistration.cpp
        extensions/script/ScriptInvocation.cpp
        extensions/script/ScriptCapabilityContext.cpp
        extensions/script/ScriptCapabilityContextInternal.h
        extensions/registry/ExtensionActivationState.cpp
        extensions/registry/EditorSurfaceContextErrors.cpp
        extensions/registry/EditorCommandErrors.cpp
        extensions/registry/ExtensionErrors.cpp
        extensions/registry/ScriptExportDescriptorErrors.cpp
        extensions/registry/ScriptInvocationErrors.cpp
        extensions/registry/ExtensionInventory.cpp
        extensions/marketplace/ExtensionMarketplace.cpp
        extensions/capabilities/asset_pipeline_points/ExternalAssetImporter.cpp
        extensions/capabilities/asset_pipeline_points/ExtensionModuleLifetime.cpp
        extensions/capabilities/asset_pipeline_points/ExternalAssetImporterConversion.cpp
        extensions/capabilities/asset_cooker/AssetCookerErrors.cpp
        extensions/capabilities/asset_cooker/AssetCookerRegistry.cpp
        extensions/capabilities/project_validator/ProjectValidatorRegistry.cpp
        extensions/capabilities/pipeline_step/PipelineStepRegistry.cpp
        extensions/capabilities/toolchain_provider/ToolchainProviderRegistry.cpp
)

target_sources(HoroExtensions PRIVATE
        extensions/host/NativeExtensionServiceShape.cpp
        extensions/host/NativeExtensionServiceCalls.cpp
        extensions/host/NativeExtensionServicePublication.cpp
        extensions/host/NativeExtensionServiceAbi.cpp
        extensions/host/NativeExtensionScriptSession.cpp
        extensions/host/ExtensionReferenceConformance.cpp)

add_library(HoroExtensionLuaBindings STATIC extensions/script/LuaExtensionServiceBinding.cpp)
add_library(HoroEngine::ExtensionLuaBindings ALIAS HoroExtensionLuaBindings)
target_compile_features(HoroExtensionLuaBindings PUBLIC cxx_std_20)
target_link_libraries(HoroExtensionLuaBindings PUBLIC HoroExtensions PRIVATE HoroThirdParty::Lua)

add_library(HoroEngine::Extensions ALIAS HoroExtensions)

target_compile_features(HoroExtensions PUBLIC cxx_std_20)
target_include_directories(HoroExtensions
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)
target_link_libraries(HoroExtensions
        PUBLIC HoroEngine::Foundation HoroEngine::Platform HoroEngine::Assets HoroEngine::Security
        PRIVATE nlohmann_json::nlohmann_json CURL::libcurl miniz lunasvg::lunasvg
)

# Deliberate non-installed interface: only package host composition targets share these verified staging mechanics.
add_library(HoroPackageContentStagingInternal STATIC packages/host_support/PackageContentStaging.cpp)
target_compile_features(HoroPackageContentStagingInternal PUBLIC cxx_std_20)
target_include_directories(HoroPackageContentStagingInternal PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/packages/host_support>")
target_link_libraries(HoroPackageContentStagingInternal PUBLIC HoroEngine::PackageSecurity)

# Application-owned package-to-extension composition; neither package verification nor the native host owns the other's lifecycle.
add_library(HoroPackageLifecycle STATIC
        packages/lifecycle/PackageLifecycle.cpp
        packages/lifecycle/PackageLifecycleErrors.cpp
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
target_link_libraries(HoroPackageLifecycle PUBLIC HoroEngine::Foundation HoroEngine::PackageSecurity HoroEngine::Extensions HoroEngine::Assets)
target_link_libraries(HoroPackageLifecycle PRIVATE HoroPackageContentStagingInternal)

add_library(HoroPackageGameplayHost STATIC packages/gameplay/GameplayPackageModuleHost.cpp)
add_library(HoroEngine::PackageGameplayHost ALIAS HoroPackageGameplayHost)
target_compile_features(HoroPackageGameplayHost PUBLIC cxx_std_20)
target_link_libraries(HoroPackageGameplayHost PUBLIC HoroEngine::PackageLifecycle HoroEngine::GameplayModuleHost HoroEngine::GameplayLua
    PRIVATE HoroPackageContentStagingInternal)


# Application coordination is shared; adapters depend on it, never the inverse.
add_library(HoroPackageApplication STATIC
        application/packages/PackageApplication.cpp
        application/packages/PackageApplicationProgress.cpp
        application/packages/PackageApplicationPlan.cpp
)
add_library(HoroEngine::PackageApplication ALIAS HoroPackageApplication)
target_compile_features(HoroPackageApplication PUBLIC cxx_std_20)
target_link_libraries(HoroPackageApplication PUBLIC HoroEngine::PackageLifecycle)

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
    configure_file("mcp/Editor${command}McpTools.h"
        "${_horo_mcp_editor_command_headers}/Editor${command}McpTools.h" COPYONLY)
    configure_file("editor/screens/workspace/commands/Editor${command}CommandEndpoint.h"
        "${_horo_mcp_editor_command_headers}/Editor${command}CommandEndpoint.h" COPYONLY)
endforeach ()
configure_file(mcp/EditorCommandMcpSession.h "${_horo_mcp_editor_command_headers}/EditorCommandMcpSession.h" COPYONLY)
configure_file(mcp/EditorDebugCaptureMcpTools.h "${_horo_mcp_editor_command_headers}/EditorDebugCaptureMcpTools.h" COPYONLY)
configure_file(editor/screens/workspace/inspection/EditorDebugCapture.h "${_horo_mcp_editor_command_headers}/EditorDebugCapture.h" COPYONLY)
configure_file(editor/renderer/EditorViewportImageCapture.h
    "${_horo_mcp_editor_command_headers}/editor/renderer/EditorViewportImageCapture.h" COPYONLY)
configure_file(mcp/EditorMcpWorkspaceHost.h "${_horo_mcp_editor_command_headers}/EditorMcpWorkspaceHost.h" COPYONLY)
configure_file(editor/screens/workspace/commands/EditorWorkspaceCommandAccess.h
    "${_horo_mcp_editor_command_headers}/EditorWorkspaceCommandAccess.h" COPYONLY)
configure_file(editor/screens/workspace/commands/EditorInspectionMath.h
    "${_horo_mcp_editor_command_headers}/EditorInspectionMath.h" COPYONLY)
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

add_library(HoroEditorPackageAdapters STATIC editor/modals/packages/PackageModalSession.cpp)
add_library(HoroEngine::EditorPackageAdapters ALIAS HoroEditorPackageAdapters)
target_compile_features(HoroEditorPackageAdapters PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPackageAdapters PUBLIC HoroEngine::EditorServices HoroEngine::PackageApplication)
if (HORO_BUILD_EDITOR_GUI)
    target_link_libraries(HoroGui PUBLIC HoroEngine::PackageApplication PRIVATE HoroEngine::EditorPackageAdapters)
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
configure_file(runtime/assets/cooker/builtin/HeadlessMeshCooker.h "${HORO_BUILTIN_COOKER_HOST_HEADERS}/HeadlessMeshCooker.h" COPYONLY)
add_library(HoroBuiltinAssetCookerHostInternal INTERFACE)
target_include_directories(HoroBuiltinAssetCookerHostInternal INTERFACE "${HORO_BUILTIN_COOKER_HOST_HEADERS}")
target_link_libraries(HoroBuiltinAssetCookerHostInternal INTERFACE HoroEngine::Assets)

# Deliberate build-only seam to the existing v1/v2 UI Canvas authoring codec.
set(HORO_UI_CANVAS_SOURCE_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/internal/ui-canvas-source")
file(MAKE_DIRECTORY "${HORO_UI_CANVAS_SOURCE_HEADERS}")
configure_file(editor/ui/canvas/UiCanvasDocumentSerialization.h "${HORO_UI_CANVAS_SOURCE_HEADERS}/UiCanvasDocumentSerialization.h" COPYONLY)
add_library(HoroUiCanvasSourceHostInternal INTERFACE)
target_include_directories(HoroUiCanvasSourceHostInternal INTERFACE "${HORO_UI_CANVAS_SOURCE_HEADERS}")
target_link_libraries(HoroUiCanvasSourceHostInternal INTERFACE HoroEngine::EditorServices HoroEngine::RuntimeUi)

add_library(HoroPrefabCookHost STATIC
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
target_link_libraries(HoroPrefabCookHost PRIVATE HoroEngine::PrefabProjectSettings HoroEngine::ProjectSettings)
target_link_libraries(HoroPrefabCookHost PRIVATE HoroEngine::AnimationAssetCook HoroUiCanvasSourceHostInternal)
target_link_libraries(HoroPrefabCookHost
        PUBLIC HoroEngine::Application HoroEngine::Assets HoroEngine::EditorServices
               HoroPackageSecurity HoroEngine::PrefabAuthoring HoroEngine::SceneCook
        PRIVATE HoroEngine::SceneRuntimeConversion nlohmann_json::nlohmann_json)

# Runtime host evidence capture has no Prefab cook or Editor dependency. The cook
# convenience target retains its existing public contract by linking this owner.
add_library(HoroProjectPhysicsCapture STATIC application/assets/ProjectPhysicsCapture.cpp)
add_library(HoroEngine::ProjectPhysicsCapture ALIAS HoroProjectPhysicsCapture)
target_compile_features(HoroProjectPhysicsCapture PUBLIC cxx_std_20)
target_link_libraries(HoroProjectPhysicsCapture PUBLIC HoroEngine::PhysicsSceneIntegration
        HoroEngine::SceneRuntimeConversion HoroEngine::Assets)

# Explicit application composition; portable Scene/Assets never depend back on the solver.
add_library(HoroPhysicsTriggerVolumeHost STATIC application/assets/PhysicsTriggerVolumeHost.cpp)
add_library(HoroEngine::PhysicsTriggerVolumeHost ALIAS HoroPhysicsTriggerVolumeHost)
target_compile_features(HoroPhysicsTriggerVolumeHost PUBLIC cxx_std_20)
target_link_libraries(HoroPhysicsTriggerVolumeHost PUBLIC HoroEngine::ProjectPhysicsCapture HoroEngine::PrefabCookHost
        HoroEngine::PhysicsSceneIntegration HoroEngine::SceneRuntimeConversion)

# Explicit Assets/RuntimeUi tooling bridge; generic Application has no reverse Runtime dependency.
add_library(HoroUiStyleWorkspaceApplication STATIC
        application/ui/UiStyleCook.cpp
        application/ui/UiStyleWorkspace.cpp
        application/ui/UiStyleWorkspaceCapture.cpp
        application/ui/UiStyleWorkspaceLoad.cpp
        application/ui/UiStyleWorkspaceProducer.cpp)
add_library(HoroEngine::UiStyleWorkspaceApplication ALIAS HoroUiStyleWorkspaceApplication)
target_compile_features(HoroUiStyleWorkspaceApplication PUBLIC cxx_std_20)
target_link_libraries(HoroUiStyleWorkspaceApplication PUBLIC HoroEngine::RuntimeUi HoroEngine::Assets)

# General module bindings compose the neutral authority with two concrete VMs.
include(HoroScriptModuleRuntime)
horo_add_script_module_runtime_targets()
target_sources(HoroEditorServices PRIVATE
    editor/gameplay/EditorPlayModulePrograms.cpp
    editor/gameplay/EditorPlaySessionControllerModuleScripts.cpp
    editor/gameplay/EditorPlayModuleRecovery.cpp)
target_link_libraries(HoroEditorServices PUBLIC HoroScriptModuleHostInternal)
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
    configure_file(runtime/renderer/modules/opengl/OpenGLProgramValidation.h
        "${_horo_gl_validation_headers}/OpenGLProgramValidation.h" COPYONLY)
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
