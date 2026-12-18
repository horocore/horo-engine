# CI builds capabilities; the test registry owns their executable membership.
option(HORO_CI_SONAR_COVERAGE "Register the filtered Sonar UI coverage run" OFF)
option(HORO_CI_ISOLATE_TEST_EXECUTABLES "Isolate discovered executable suites for bounded CTest parallelism" OFF)

# Audited headless suites with process-local state and temporary-file fixtures.
# Explicit case resource locks still apply after private directories are assigned.
set(HORO_CI_CASE_ISOLATED_TARGETS HoroPhysicsTests)

set(HORO_CI_AUDIO_TARGETS
    HoroAudioRealtimeSafetyHarnessTests
    HoroAudioWatchdogTests
    HoroAudioNullTests
    HoroAudioDspTests
    HoroCoreAudioDspTests
    HoroAudioCommandTests
    HoroAudioMixerTests
    HoroAudioEditorPreviewTests
    HoroAudioComponentPreviewHostTests
    HoroAudioFrontendPublicHeaderConsumer
    HoroAudioSaveIntegrationPublicHeaderConsumer
)

# The full Windows suite remains disabled. Preserve all existing focused checks
# in one headless Debug build, including their public-header compile consumers.
set(HORO_CI_WINDOWS_TARGETS
    HoroFoundationConfigurationTests
    HoroFoundationModuleDescriptorTests
    HoroFoundationModuleHostCompositionTests
    HoroSecurityBaselineTests
    HoroEditorSettingsStoreTests
    HoroFoundationPublicHeaderConsumer
    HoroSecurityCorePublicHeaderConsumer
    HoroPlatformPublicHeaderConsumer
    HoroFoundationResultTests
    HoroDynamicLibraryTests
    HoroRuntimeSaveIdentityTests
    HoroRuntimeSaveTelemetryTests
    HoroRuntimeSaveParticipantRegistryTests
    HoroRuntimeSaveCaptureSnapshotTests
    HoroRuntimeSaveOperationTests
    HoroRuntimeSaveAutosaveSchedulerTests
    HoroRuntimeSavedSceneBootstrapTests
    HoroPlatformCloudProviderChecks
    HoroPlatformServicesCompositionTests
    HoroPlatformServicesPublicHeaderConsumer
    HoroRuntimeSaveCloudRevisionMetadataTests
    HoroAnimationGraphValueAllocationTests
    HoroAnimationDocumentTests
    HoroBlackboardSchemaDocumentTests
    HoroUiStyleWorkspaceTests
    HoroFoundationJobSystemTests
    HoroAssetLoadResultAllocationTests
    HoroRuntimeSceneAssetDiscoveryTests
    HoroAssetIdAllocationTests
    HoroOperationIdentityAllocationTests
    HoroPrefabMetricsTests
    HoroPrefabPersistenceTests
    HoroEditorPlaySavePrefabTests
    HoroPrefabPersistencePublicConsumer
    HoroProjectVersionPublicHeaderConsumer
    HoroPrefabOverridesPublicHeaderConsumer
    HoroPrefabPersistencePublicHeaderConsumer
    HoroScriptModuleRuntimeAdapterTests
    HoroModuleScriptHeadlessTests
    HoroModuleScriptProductHostTests
    HoroModuleScriptCliTests
    HoroScriptModuleRuntimePublicHeaderConsumer
    HoroLuaScriptModuleRuntimePublicHeaderConsumer
    HoroJavaScriptModuleRuntimePublicHeaderConsumer
    HoroFoundationJsonTests
    HoroSceneSourceTests
    HoroPrefabComponentProjectionTests
    HoroColorPipelineTests
    HoroColorCreativeLookPackageTests
    HoroVisualAccessibilityTests
    HoroVisualAccessibilityContractConsumer
    HoroContrastContractConsumer
    HoroCollisionPolicyTests
    HoroProjectCollisionSettingsTests
    HoroCollisionSettingsPublicConsumer
    HoroPublicationLockFoundationConsumer
    HoroProjectCollisionSettingsPublicHeaderConsumer
    HoroWorkspaceLayoutPersistenceTests
    HoroWorkspaceLiveProtocolTests
    HoroWorkspaceLiveCliTests
    HoroWorkspaceRecoveryPublicHeaderConsumer
    HoroEditorNavigationDocumentTests
    HoroNavigationInspectorSessionTests
    HoroNavigationProjectPolicyTests
    HoroNavigationProjectSettingsTests
    HoroNavigationProjectSettingsPublicConsumer
    HoroPhysicsTests
    HoroPhysicsCollisionTests
    HoroCharacterSceneProductTests
    HoroEditorPlaySessionControllerTests
    HoroProjectPhysicsCaptureBoundaryConsumer
    HoroEditorDecisionGraphModelTests
    HoroEditorDecisionGraphHistoryTests
    HoroEditorDecisionLayoutStorageTests
    HoroEditorDecisionSaveJournalTests
    HoroEditorBlackboardUsageReviewTests
    HoroPrefabSceneCookHostTests
    HoroPhysicsTriggerVolumeHostTests
    HoroPrefabAIGroupTests
    HoroPrefabBuiltinProjectionPublicConsumer
    HoroPhysicsTriggerVolumeHostContractConsumer
    HoroPhysicsTriggerVolumeHostPublicHeaderConsumer
    HoroTriggerVolumeConversionPublicHeaderConsumer
    HoroSceneCookPublicHeaderConsumer
    HoroPhysicsSceneIntegrationPublicHeaderConsumer
    HoroPrefabCookHostPublicHeaderConsumer
    HoroPhysicsPublicHeaderConsumer
    HoroGameplayPhysicsTests
    HoroGameplayRuntimeTests
    HoroGameplayTypeIdentityTests
    HoroGameModuleHostTests
    HoroLuaBehaviorTests
    HoroGameplayCharacterIntegrationPublicHeaderConsumer
    HoroGameplayPhysicsIntegrationPublicHeaderConsumer
    HoroGameplayModuleHostPublicHeaderConsumer
    HoroGameplayApiPublicHeaderConsumer
    HoroGameplayRuntimePublicHeaderConsumer
    HoroGameplayLuaPublicHeaderConsumer
    HoroGameplayPhysicsPublicHeaderConsumer
    HoroGameplayPhysicsSdkHostConsumer

    HoroWorldStreamingTests
    HoroWorldStreamingPublicHeaderConsumer
    HoroStreamingSourcePlannerBenchmark
    HoroDestructionCellTests
    HoroDestructionSaveTests
    HoroDestructionSavePublicConsumer
    HoroDestructionSaveIntegrationPublicHeaderConsumer
    HoroDestructionApiPublicHeaderConsumer
    HoroDestructionReplicationTests
    HoroDestructionReplicationPublicHeaderConsumer
    HoroRuntimeSceneCellPayloadTests
    HoroAudioSceneExtractionTests
    HoroSceneCellPayloadPublicHeaderConsumer
    HoroWorldCookIntegrationTests
    HoroWorldCookIntegrationConsumer
    HoroWorldCookIntegrationPublicHeaderConsumer
    HoroWorldStreamingPublicHeaderConsumer
    HoroWorldArtifactCodecTests
    HoroWorldArtifactCodecConsumer
    HoroAnimationApiTests
    HoroAnimationGraphPublicHeaderConsumer
    HoroLightCullingTests
    HoroLightSceneExtractionTests
    HoroLightFramePoolTests
    HoroAITaskSchedulerTests
    HoroAIFoundationQualificationTests
    HoroAITaskSchedulerPublicConsumer
    HoroGameplayAiTests
    HoroGameplayAiContractConsumer
    HoroGameplayAiIntegrationPublicHeaderConsumer
    HoroGameplayAiScriptBridgePublicHeaderConsumer
    HoroGameplayApiPublicHeaderConsumer
    HoroGameplayModuleHostPublicHeaderConsumer
    HoroExtensionsPublicHeaderConsumer
    HoroAITests
    HoroAICoreTests
    HoroDecisionGraphCompilerTests
    HoroAISceneModelTests
    HoroAISceneModelPublicHeaderConsumer
    HoroAISightTests
    HoroAINavigationTests
    HoroAINavigationIntegrationPublicHeaderConsumer
    HoroAIPublicHeaderConsumer
    HoroAISceneIntegrationPublicHeaderConsumer
    HoroAISaveIntegrationPublicHeaderConsumer
    HoroAISightIntegrationPublicHeaderConsumer
    HoroGameplayPerceptionIntegrationPublicHeaderConsumer
    HoroMaterialBindingTests
    HoroMaterialBindingPublicHeaderConsumer
    HoroMultiviewSceneExtractionPublicHeaderConsumer
    HoroD3D12InitializationTests
    HoroD3D12ResourceTests
    HoroPlayTopologyTests
    HoroPlayTopologyPublicHeaderConsumer
    HoroReplicationStateCodecTests
    HoroNetworkDebuggerTests
    HoroNetworkTransportPackageTests
    HoroNetworkTransportPackagePublicHeaderConsumer
    HoroNetworkSchemaReleaseTests
    HoroNetworkSchemaReleasePublicHeaderConsumer
    HoroNetworkDebuggerPublicHeaderConsumer
    HoroTerrainAuthoringTests
    HoroTerrainAuthoringPublicHeaderConsumer
    HoroPCGTests
    HoroPCGTerrainAdapterTests
    HoroPCGSceneAdapterTests
    HoroPCGSceneAdapterPublicHeaderConsumer
    HoroPCGSceneOutputContractConsumer
    HoroPCGPublicHeaderConsumer
    HoroPCGTerrainAdapterPublicHeaderConsumer
    HoroPCGSceneBakeTests
    HoroPCGSceneBakeContractConsumer
    HoroPCGSceneBakePublicHeaderConsumer
    HoroEditorNavigationSettingsWorkflowPublicHeaderConsumer
    HoroWorldBakeApplicationTests
    HoroWorldBakeApplicationPublicHeaderConsumer
    HoroPartitionedWorldWorkspaceTests
    HoroWorldSourceGeometryTests
    HoroTransformGizmoMathTests
    HoroEditorViewportCaptureTests
    HoroGameViewportPresentationTests
    HoroGameInspectionTests
    HoroAssetBrowserViewTests
    HoroEditorAiAuthoringWidgetsTests
    HoroEditorViewportNavigationTests
    HoroEditorInspectorRegistryTests
    HoroInspectorBehaviorBindingTests
    HoroInspectorBehaviorPublicHeaderConsumer
    HoroPCGDocumentTests
    HoroPCGWorkspaceModelTests
    HoroPCGDocumentPublicHeaderConsumer
    HoroMixerDocumentTests
    HoroAudioApiTests
    HoroAudioSceneModelTests
    ${HORO_CI_AUDIO_TARGETS}
    HoroCliCommandRegistryTests
    HoroCliOutputPublicHeaderConsumer
    HoroCliProductionOutputContract
    HoroCliMcpServeTests
    HoroPlatformTests
    HoroPlatformRequestTests
    HoroPlatformProviderAdmissionTests
    HoroPlatformServicesCompositionTests
    HoroPlatformFriendsPublicConsumer
    HoroPlatformServicesPublicHeaderConsumer
    HoroPlatformServicesExtensionPublicHeaderConsumer
    HoroImmutableFileStorageTests
    HoroUpdateZipPackageProducerTests
    HoroVfxApiTests
    HoroVfxRenderExtractionTests
    HoroVfxApiPublicHeaderConsumer
    HoroRenderApiPublicHeaderConsumer
    HoroRenderFrontendPublicHeaderConsumer
    HoroRuntimeScenePublicHeaderConsumer
    HoroRuntimeSceneCorePublicHeaderConsumer
    HoroAudioSceneExtractionPublicHeaderConsumer
    HoroCinematicModelTests
    HoroSequenceReplay
    HoroFractureDocumentTests
    HoroFractureDocumentPublicHeaderConsumer
    HoroCinematicRuntimeTests
    HoroCameraCutRuntimeTests
    HoroCameraCutPublicHeaderConsumer
    HoroCinematicPropertyIntegrationTests
    HoroCinematicModelPublicHeaderConsumer
    HoroCinematicRuntimePublicHeaderConsumer
    HoroEditorServiceRegistryPublicHeaderConsumer
    HoroEditorWorkspaceLayoutPublicHeaderConsumer
    HoroEditorAudioPreviewPublicHeaderConsumer
    HoroEditorSettingsPublicHeaderConsumer
    HoroEditorMicrophoneControlsPublicHeaderConsumer
    HoroWorkspaceCommandContractsPublicHeaderConsumer
    HoroGameplayBuildContractsPublicHeaderConsumer
    HoroEditorSurfaceIdentityTests
    HoroSourceFileOpenServiceTests
    HoroPrefabTests
    HoroPrefabOverrideModelPublicHeaderConsumer
    HoroPrefabAuthoringPublicHeaderConsumer
    HoroSceneSourceModelPublicHeaderConsumer
    HoroSceneSourcePublicHeaderConsumer
    HoroSceneRuntimeConversionPublicHeaderConsumer
    HoroSceneRuntimeConversionTests
    HoroSceneDocumentTests
    HoroEditorPrefabCreationTests
    HoroEditorPrefabAssetPreviewTests
    HoroEditorPrefabApplyTests
    HoroEditorPrefabDocumentSessionTests
    HoroEditorPrefabHierarchyModelTests
    HoroEditorPrefabHierarchyTests
    HoroEditorPrefabSourceCaptureTests
    HoroSceneDocumentCoreTests
    HoroEditorSceneFileWatchTests
    HoroPrefabSceneExpansionTests
    HoroPrefabSceneExpansionContractConsumer
    HoroAssetIdentityTests
    HoroAssetSourcePublicationTests
    HoroAssetRegistryTests
    HoroAssetCookServiceTests
    HoroAssetsPublicHeaderConsumer
    HoroInputTests
    HoroInputPresentationTests
    HoroRuntimeConsoleTests
    HoroRuntimeConsolePublicHeaderConsumer
    HoroRuntimeConsoleStartupPublicHeaderConsumer
    HoroRuntimeConsoleUiPublicHeaderConsumer
    HoroRuntimeConsoleDefaultsPublicHeaderConsumer
    HoroRuntimeConsoleProductTests
    HoroRuntimeConsoleScenePublicHeaderConsumer
    HoroRuntimeConsoleSceneTests
    HoroAndroidInputTests
    HoroAndroidInputIntegrationPublicHeaderConsumer
    HoroCharacterInputTests
    HoroCharacterInputPublicHeaderConsumer
    HoroInputSdlTests
    HoroRuntimeUiInputTests
    HoroRuntimeUiInputDebuggerTests
    HoroRuntimeUiInputDebuggerContractConsumer
    HoroRuntimeUiAnimationIntegrationTests
    HoroRuntimeUiAnimationIntegrationPublicHeaderConsumer
    HoroRuntimeUiHitTestingTests
    HoroRuntimeUiEventDispatchTests
    HoroRuntimeUiPointerPublicHeaderConsumer
    HoroRuntimeUiTextUnicodeTests
    HoroRuntimeUiDocumentTests
    HoroRuntimeUiBindingTests
    HoroRuntimeUiLayoutTests
    HoroRuntimeUiAccessibilityTests
    HoroUiTemplateGraphTests
    HoroRuntimeUiUnicodeStartupTests
    HoroRuntimeUiUnicodeLifecycleTests
    HoroRuntimeUiTextShapingTests
    HoroRuntimeUiTextLayoutTests
    HoroRuntimeUiPublicHeaderConsumer
    HoroRuntimeUiCorePublicHeaderConsumer
    HoroRuntimeUiOverlayLifecycleTests
    HoroRuntimeUiHudAssociationTests
    HoroRuntimeUiHudPublicHeaderConsumer
    HoroRuntimeUiSceneReconciliationTests
    HoroRuntimeUiSceneReconciliationPublicHeaderConsumer
    HoroGameplayRuntimeUiSdkHostConsumer
    HoroRuntimeUiCapabilityTests
    HoroRuntimeUiHotReloadTests
    HoroRuntimeUiHotReloadPublicHeaderConsumer
    HoroSceneIdentityPublicHeaderConsumer
    HoroSceneIdentityContractConsumer
    HoroRuntimeUiScreenTransitionTests
    HoroRuntimeUiScreenTransitionPublicHeaderConsumer
    HoroInputPublicHeaderConsumer
    HoroExtensionManagerTests
    HoroReferenceExtensionQualification
    HoroEditorActivityBoundaryTests

    HoroPackageLifecycleTests
    HoroPlatformProviderPackageTests
    HoroPackageHostSurfacePublicHeaderConsumer
    HoroFoundationPublicHeaderConsumer
    HoroPlatformPublicHeaderConsumer
    HoroPlatformServicesExtensionPublicHeaderConsumer
    HoroPackageApplicationTests
    HoroPackageApplicationPublicHeaderConsumer
    HoroCliPackageAdaptersPublicHeaderConsumer
    HoroMcpPackageAdaptersPublicHeaderConsumer
    HoroEditorPackageAdaptersPublicHeaderConsumer
    HoroPackageLifecyclePublicHeaderConsumer
    HoroMcpSessionTests
    HoroMcpSessionPublicHeaderConsumer
    HoroProjectCodeQueryTests
    HoroProjectReadFilesTests
    HoroMcpProjectCodeQueryTests
    HoroSourceDocumentCodeQueryTests
    HoroProjectReadFilesApiPublicHeaderConsumer
    HoroPlatformProjectReadFilesPublicHeaderConsumer
    HoroProjectCodeQueryPublicHeaderConsumer
    HoroMcpProjectCodeQueryPublicHeaderConsumer
    HoroSourceDocumentCodeQueryPublicHeaderConsumer
    HoroRuntimeSaveIdentityTests
    HoroRuntimeSaveRootResolverTests
    HoroRuntimeSaveStorageQualificationTests
    HoroSaveStorageUserStateQualificationTests
    HoroRuntimeSaveFilesystemLockTests
    HoroRuntimeSaveSlotCommitTransactionTests
    HoroRuntimeSaveSlotLifecycleTests
    HoroSaveSlotLifecyclePublicHeaderConsumer
    HoroRuntimeSaveRestoreTransactionTests
    HoroSaveGameplayCheckpointPublicHeaderConsumer
    HoroRuntimeSaveEventTriggersTests
    HoroSaveEventTriggersPublicHeaderConsumer
    HoroRuntimePublicHeaderConsumer
    HoroSaveCanonicalDataPublicHeaderConsumer
    HoroTerrainSourceArtifactTests
    HoroTerrainSourceArtifactPublicHeaderConsumer
    HoroTerrainPayloadManifestTests
    HoroTerrainPayloadManifestPublicHeaderConsumer
    HoroTerrainProducerSnapshotTests
    HoroTerrainProducerSnapshotPublicHeaderConsumer
    HoroTerrainRenderIntegrationTests
    HoroTerrainRenderIntegrationPublicHeaderConsumer
    HoroNavigationRuntimeTests
    HoroNavigationBakeJobsTests
    HoroNavigationBakeJobsPublicHeaderConsumer
    HoroNavigationTransportReservationTests
    HoroNavigationCharacterAdapterTests
    HoroNavigationRuntimeQualificationTests
    HoroNavigationCharacterAdapterPublicConsumer
    HoroNavigationCharacterIntegrationPublicHeaderConsumer
    HoroNavigationCoordinatorPublicConsumer
    HoroGameplayNavigationIntegrationPublicHeaderConsumer
    HoroGameplayApiPublicHeaderConsumer
    HoroGameplayRuntimePublicHeaderConsumer
    HoroGameplayModuleHostPublicHeaderConsumer
    HoroGameplayLuaPublicHeaderConsumer
    HoroNavigationRuntimePublicHeaderConsumer
    HoroGameplayNavigationTests
    HoroGameplayNavigationPublicConsumer
    HoroNavigationBakeServiceTests
    HoroNavigationBakeApplicationTests
    HoroNavigationBakeAdapterTests
    HoroNavigationNativeCliTests
    HoroNavigationHostErrorTests
    HoroNavigationProjectBakeInputNativeTests
    HoroEditorNavigationBakeHostTests
)

# The headless preset has no dock or game panel. Their isolated profiles still
# register these tests for focused runs without the full editor.
if(NOT HORO_BUILD_EDITOR_GUI AND NOT HORO_EDITOR_DOCK_ONLY)
    list(REMOVE_ITEM HORO_CI_WINDOWS_TARGETS HoroAssetBrowserViewTests HoroEditorAiAuthoringWidgetsTests)
endif()
if(NOT HORO_BUILD_EDITOR_GUI AND NOT HORO_EDITOR_GAME_INSPECTION_ONLY)
    list(REMOVE_ITEM HORO_CI_WINDOWS_TARGETS HoroGameInspectionTests)
endif()

if(HORO_BUILD_EDITOR_GUI OR HORO_EDITOR_WORLD_COMPOSITION_ONLY)
    list(APPEND HORO_CI_WINDOWS_TARGETS HoroWorldSourceViewportTests)
endif()

if(WIN32)
    list(APPEND HORO_CI_WINDOWS_TARGETS
        HoroProcessImageIdentityTests
        HoroPhysicsStateCodecTests
        HoroPhysicsStateHostLifecycleTests)
    if(HORO_BUILD_PHYSICS_NATIVE)
        list(APPEND HORO_CI_WINDOWS_TARGETS
            HoroPhysicsStateWorldTests
            HoroPhysicsStateNativeTests)
    endif()
endif()

if(NOT HORO_RUNTIME_CONSOLE_PROFILE STREQUAL "Editor" AND NOT HORO_RUNTIME_CONSOLE_PROFILE STREQUAL "Development")
    list(REMOVE_ITEM HORO_CI_WINDOWS_TARGETS HoroRuntimeConsoleSceneTests)
endif()

set(HORO_CI_NAVIGATION_TARGETS
    HoroNavigationSceneModelTests
    HoroNavigationAuthoringModelTests
    HoroNavigationBakeJobsTests
    HoroNavigationBakeJobsPublicHeaderConsumer
    HoroEditorNavigationDocumentTests
    HoroNavigationProjectPolicyTests
    HoroNavigationProjectSettingsTests
    HoroNavigationProjectSettingsPublicConsumer
    HoroGameplayNavigationIntegrationPublicHeaderConsumer
    HoroGameplayApiPublicHeaderConsumer
    HoroGameplayRuntimePublicHeaderConsumer
    HoroGameplayModuleHostPublicHeaderConsumer
    HoroGameplayLuaPublicHeaderConsumer
    HoroNavigationRuntimePublicHeaderConsumer
    HoroGameplayNavigationTests
    HoroGameplayNavigationPublicConsumer
    HoroNavigationRuntime
    HoroNavigationNull
    HoroNavigationRecastDetour
    HoroNavigationApiPublicHeaderConsumer
    HoroNavigationCoordinatorPublicConsumer
    HoroNavigationNullPublicHeaderConsumer
    HoroNavigationRecastDetourPublicHeaderConsumer
    HoroNavigationBakeServicePublicHeaderConsumer
    HoroNavigationBakeDiagnosticsPublicConsumer
    HoroNavigationCharacterAdapterTests
    HoroNavigationRuntimeQualificationTests
    HoroNavigationCharacterAdapterPublicConsumer
    HoroNavigationCharacterIntegrationPublicHeaderConsumer
)

set(HORO_CI_NETWORK_TARGETS
    HoroNetworkTransportGnsTests
    HoroNetworkApiPublicHeaderConsumer
)

# These editor-labelled suites were explicitly run by the coverage workflow.
set(HORO_SONAR_EDITOR_TARGETS
    HoroEditorPlaySavePrefabTests
    HoroModuleScriptProductHostTests
    HoroSourceSyntaxTests
    HoroEditorPlaySessionControllerTests
    HoroSettingsModalLifecycleTests
    HoroSettingsModalPresentationTests
    HoroEditorWorkspaceControllerTests
    HoroEditorNavigationDocumentTests
    HoroNavigationProjectPolicyTests
    HoroNavigationProjectSettingsTests
    HoroNavigationProjectSettingsPublicConsumer
    HoroPackageApplicationTests
    HoroFractureDocumentTests
    HoroTerrainAuthoringTests
    HoroMixerDocumentTests
    HoroCameraCutEditorIntegrationTests
    HoroCinematicPropertyIntegrationTests
    HoroConfiguredEditorUpdateBackendTests
    HoroSourceDocumentCodeQueryTests
)

function(horo_ci_catch_labels target)
    if(target IN_LIST HORO_CI_AUDIO_TARGETS)
        list(APPEND ARG_LABELS realtime-safety)
        list(APPEND ARG_PROPERTIES TIMEOUT 90)
    endif()
    # The AI integration case launches multiple headless processes across 50+ Catch sections.
    if(WIN32 AND target STREQUAL "HoroGameplayPhysicsTests")
        list(APPEND ARG_PROPERTIES TIMEOUT 240)
    endif()
    # Signed XR lifecycle sections each install and verify a fresh package in Debug.
    if(target STREQUAL "HoroRenderVulkanTests" AND TARGET HoroScriptedOpenXRLoader)
        list(APPEND ARG_PROPERTIES TIMEOUT 240)
    endif()
    if(target IN_LIST HORO_CI_WINDOWS_TARGETS)
        list(APPEND ARG_LABELS ci-windows)
    endif()
    if(NOT "${ARG_LABELS}" MATCHES "(^|;)(gui|editor)(;|$)" OR target IN_LIST HORO_SONAR_EDITOR_TARGETS)
        list(APPEND ARG_LABELS sonar-coverage)
    endif()
    list(REMOVE_DUPLICATES ARG_LABELS)
    set(ARG_LABELS "${ARG_LABELS}" PARENT_SCOPE)
    set(ARG_PROPERTIES "${ARG_PROPERTIES}" PARENT_SCOPE)
endfunction()

function(horo_ci_test_runtime_root target output)
    set(root "${CMAKE_CURRENT_BINARY_DIR}/ci-runtime/${target}")
    if(CMAKE_HOST_WIN32)
        if(DEFINED ENV{RUNNER_TEMP} AND NOT "$ENV{RUNNER_TEMP}" STREQUAL "")
            set(host_temporary_root "$ENV{RUNNER_TEMP}")
        elseif(DEFINED ENV{LOCALAPPDATA} AND NOT "$ENV{LOCALAPPDATA}" STREQUAL "")
            # TEMP/TMP may already point into a parent test's isolated namespace.
            # LOCALAPPDATA retains the stable host root during nested fixture configuration.
            set(host_temporary_root "$ENV{LOCALAPPDATA}/Temp")
        elseif(DEFINED ENV{TEMP} AND NOT "$ENV{TEMP}" STREQUAL "")
            set(host_temporary_root "$ENV{TEMP}")
        elseif(DEFINED ENV{TMP} AND NOT "$ENV{TMP}" STREQUAL "")
            set(host_temporary_root "$ENV{TMP}")
        else()
            message(FATAL_ERROR "Windows test isolation requires an absolute host temporary root")
        endif()
        file(TO_CMAKE_PATH "${host_temporary_root}" host_temporary_root)
        if(NOT IS_ABSOLUTE "${host_temporary_root}")
            message(FATAL_ERROR "Windows test isolation requires an absolute host temporary root")
        endif()
        # Keep classic Win32 fixture I/O below MAX_PATH without sharing namespaces
        # between build compositions. Reject a shortened-key collision explicitly.
        file(REAL_PATH "${CMAKE_CURRENT_BINARY_DIR}" build_identity)
        set(runtime_identity "${build_identity}\n${target}")
        string(SHA256 build_key "${runtime_identity}")
        string(SUBSTRING "${build_key}" 0 16 build_key)
        set(namespace "${host_temporary_root}/hci/${build_key}")
        file(MAKE_DIRECTORY "${namespace}")
        set(identity_file "${namespace}/identity.txt")
        if(EXISTS "${identity_file}")
            file(READ "${identity_file}" existing_identity)
            if(NOT existing_identity STREQUAL runtime_identity)
                message(FATAL_ERROR "CI temporary build namespace collision")
            endif()
        else()
            file(WRITE "${identity_file}" "${runtime_identity}")
        endif()
        set(root "${namespace}")
    endif()
    file(MAKE_DIRECTORY "${root}")
    file(REAL_PATH "${root}" root)
    set(${output} "${root}" PARENT_SCOPE)
endfunction()

function(horo_ci_catch_properties target)
    # Apply properties after discovery: Catch flattens list-valued properties
    # into separate arguments, corrupting labels and subsequent key/value pairs.
    set(properties "LABELS [==[${ARG_LABELS}]==]")
    foreach(property IN LISTS ARG_PROPERTIES)
        string(APPEND properties " [==[${property}]==]")
    endforeach()
    set(isolation "")
    if(HORO_CI_ISOLATE_TEST_EXECUTABLES)
        horo_ci_test_runtime_root("${target}" runtime_root)
        if(target IN_LIST HORO_CI_CASE_ISOLATED_TARGETS AND NOT "${ARG_LABELS}" MATCHES "(^|;)(gpu|display|realtime-safety)(;|$)")
            set(case_properties "${CMAKE_CURRENT_BINARY_DIR}/${target}_case_isolation.cmake")
            configure_file("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/HoroCiCaseIsolation.cmake.in" "${case_properties}" @ONLY)
            string(APPEND isolation "    include([==[${case_properties}]==])\n")
        else()
            # Unaudited suites may share fixture names; keep their cases locked.
            file(MAKE_DIRECTORY "${runtime_root}/work" "${runtime_root}/tmp" "${runtime_root}/home")
            set(suite_locks "horo-suite-${target}")
            set(suite_environment "TMPDIR=set:${runtime_root}/tmp;TMP=set:${runtime_root}/tmp;TEMP=set:${runtime_root}/tmp;HOME=set:${runtime_root}/home;USERPROFILE=set:${runtime_root}/home")
            string(APPEND isolation
                # Host temporary cleanup can run between configure and CTest.
                # Restore only this suite's already isolated directories on each invocation.
                "    file(MAKE_DIRECTORY [==[${runtime_root}/work]==] [==[${runtime_root}/tmp]==] [==[${runtime_root}/home]==])\n"
                "    set_tests_properties(\${${target}_TESTS} PROPERTIES WORKING_DIRECTORY [==[${runtime_root}/work]==])\n"
                "    set_tests_properties(\${${target}_TESTS} PROPERTIES RESOURCE_LOCK [==[${suite_locks}]==])\n"
                "    set_tests_properties(\${${target}_TESTS} PROPERTIES ENVIRONMENT_MODIFICATION [==[${suite_environment}]==])\n")
        endif()
        if("${ARG_LABELS}" MATCHES "(^|;)(gpu|display|realtime-safety)(;|$)")
            string(APPEND isolation "    set_tests_properties(\${${target}_TESTS} PROPERTIES RUN_SERIAL TRUE)\n")
        endif()
    endif()
    set(properties_file "${CMAKE_CURRENT_BINARY_DIR}/${target}_properties.cmake")
    file(GENERATE OUTPUT "${properties_file}" CONTENT
        "if(${target}_TESTS)\n    set_tests_properties(\${${target}_TESTS} PROPERTIES ${properties})\n${isolation}endif()\n")
    set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${properties_file}")
endfunction()

function(horo_register_windows_focused_test target owner)
    if(NOT TARGET ${owner} OR NOT target IN_LIST HORO_CI_WINDOWS_TARGETS)
        message(FATAL_ERROR "Invalid Windows focused test registration: ${owner} -> ${target}")
    endif()
    set_property(GLOBAL APPEND_STRING PROPERTY HORO_CI_WINDOWS_FOCUSED_TESTS "${owner}\t${target}\n")
endfunction()

function(horo_register_linux_focused_test target)
    get_target_property(target_sources ${target} SOURCES)
    get_target_property(source_directory ${target} SOURCE_DIR)
    set(focused_sources ${ARGN})
    if(NOT focused_sources)
        set(focused_sources ${target_sources})
        list(FILTER focused_sources INCLUDE REGEX "\\.cpp$")
        list(LENGTH focused_sources source_count)
        if(NOT source_count EQUAL 1)
            message(FATAL_ERROR "Linux focused test registration for ${target} requires an explicit source list")
        endif()
    endif()
    foreach(source IN LISTS focused_sources)
        if(NOT source IN_LIST target_sources)
            message(FATAL_ERROR "Linux focused test ${target} does not compile ${source}")
        endif()
        cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY "${source_directory}" NORMALIZE)
        cmake_path(RELATIVE_PATH source BASE_DIRECTORY "${PROJECT_SOURCE_DIR}")
        if(NOT source MATCHES "^tests/unit/[^\t\r\n]+\\.cpp$")
            message(FATAL_ERROR "Linux focused test ${target} requires a unit-test C++ source: ${source}")
        endif()
        set_property(GLOBAL APPEND_STRING PROPERTY HORO_CI_LINUX_FOCUSED_TESTS "${source}\t${target}\n")
    endforeach()
endfunction()

function(horo_register_linux_focused_production owner)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_GENERATOR STREQUAL "Ninja")
        return()
    endif()
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "SOURCES;TESTS;BUILD_ONLY")
    if(NOT TARGET "${owner}" OR NOT ARG_SOURCES OR NOT ARG_TESTS OR ARG_UNPARSED_ARGUMENTS OR ARG_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "Invalid Linux focused production registration: ${owner}")
    endif()
    get_target_property(target_sources "${owner}" SOURCES)
    get_target_property(source_directory "${owner}" SOURCE_DIR)
    foreach(source IN LISTS ARG_SOURCES)
        if(NOT source IN_LIST target_sources)
            message(FATAL_ERROR "Linux focused production target ${owner} does not compile ${source}")
        endif()
        cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY "${source_directory}" NORMALIZE)
        cmake_path(RELATIVE_PATH source BASE_DIRECTORY "${PROJECT_SOURCE_DIR}")
        if(NOT source MATCHES "^(src|apps)/[^\t\r\n]+\\.cpp$")
            message(FATAL_ERROR "Linux focused production target ${owner} requires a production C++ source: ${source}")
        endif()
        set_property(GLOBAL APPEND_STRING PROPERTY HORO_CI_LINUX_FOCUSED_PRODUCTION "source\t${owner}\t${source}\n")
    endforeach()
    foreach(target IN LISTS ARG_TESTS ARG_BUILD_ONLY)
        if(NOT TARGET "${target}")
            message(FATAL_ERROR "Linux focused production target ${owner} requires executable ${target}")
        endif()
        get_target_property(type "${target}" TYPE)
        if(NOT type STREQUAL "EXECUTABLE")
            message(FATAL_ERROR "Linux focused production target ${owner} requires executable ${target}")
        endif()
        if(target IN_LIST ARG_TESTS)
            set(role "test")
        else()
            set(role "build-only")
        endif()
        set(artifact "$<PATH:RELATIVE_PATH,$<TARGET_FILE:${target}>,${PROJECT_BINARY_DIR}>")
        set_property(GLOBAL APPEND_STRING PROPERTY HORO_CI_LINUX_FOCUSED_PRODUCTION "${role}\t${owner}\t${target}\t${artifact}\n")
    endforeach()
endfunction()

function(horo_generate_linux_focused_test_registry)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_GENERATOR STREQUAL "Ninja")
        get_property(focused_tests GLOBAL PROPERTY HORO_CI_LINUX_FOCUSED_TESTS)
        file(GENERATE OUTPUT "${PROJECT_BINARY_DIR}/linux-focused-tests.tsv" CONTENT "${focused_tests}")
        get_property(isolated_tests GLOBAL PROPERTY HORO_CI_LINUX_ISOLATED_TESTS)
        file(GENERATE OUTPUT "${PROJECT_BINARY_DIR}/linux-isolated-tests.tsv" CONTENT "${isolated_tests}")
        get_property(focused_production GLOBAL PROPERTY HORO_CI_LINUX_FOCUSED_PRODUCTION)
        file(GENERATE OUTPUT "${PROJECT_BINARY_DIR}/linux-focused-production.tsv" CONTENT "${focused_production}")
    endif()
endfunction()

function(horo_finalize_ci_suites)
    add_custom_target(HoroCiAudioRealtimeChecks DEPENDS ${HORO_CI_AUDIO_TARGETS})
    if(HORO_BUILD_INPUT_SDL3)
        # Ninja treats an unknown dependency as a file. Diagnose missing suite
        # members at configure time in the CI presets that build the full graph.
        if(HORO_CI_ISOLATE_TEST_EXECUTABLES AND HORO_BUILD_NAVIGATION_RECAST_DETOUR AND HORO_BUILD_PHYSICS_NATIVE)
            foreach(member IN LISTS HORO_CI_WINDOWS_TARGETS)
                if(NOT TARGET "${member}")
                    message(FATAL_ERROR "HoroCiWindowsChecks requires missing target ${member} (HORO_BUILD_EDITOR_GUI=${HORO_BUILD_EDITOR_GUI})")
                endif()
            endforeach()
        endif()
        add_custom_target(HoroCiWindowsChecks DEPENDS ${HORO_CI_WINDOWS_TARGETS})
        if(WIN32)
            get_property(focused_tests GLOBAL PROPERTY HORO_CI_WINDOWS_FOCUSED_TESTS)
            file(GENERATE OUTPUT "${PROJECT_BINARY_DIR}/windows-focused-tests.tsv" CONTENT "${focused_tests}")
        endif()
    endif()
    horo_generate_linux_focused_test_registry()
    add_custom_target(HoroCiNavigationChecks DEPENDS ${HORO_CI_NAVIGATION_TARGETS})
    if(HORO_BUILD_NETWORK_GNS)
        add_custom_target(HoroCiNetworkGnsChecks DEPENDS ${HORO_CI_NETWORK_TARGETS})
    endif()

    set_property(TEST
        HoroSecurityBaselineTests
        HoroSceneAllocationJunitPathContract
        HoroCharacterAllocationJunitPathContract
        HoroRuntimeUiSceneReconciliationPublicHeaderConsumer
        HoroRuntimeUiHotReloadPublicHeaderConsumer
        HoroSceneIdentityContractConsumer
        HoroPlayTopologyPublicHeaderConsumer
        HoroRuntimeUiHudPublicHeaderConsumer
        HoroNetworkDebuggerPublicHeaderConsumer
        HoroAudioCallbackLockPolicyTest
        HoroPrefabSceneExpansionContractConsumer
        HoroRuntimeUiScreenTransitionPublicHeaderConsumer
        HoroExtensionManagerTests
        HoroPlatformProviderAdmissionTests
        HoroPlatformServicesCompositionTests
        HoroPlatformFriendsPublicConsumer
        HoroNavigationCoordinatorPublicConsumer
        HoroGameplayPhysicsPublicHeaderConsumer
        HoroGameplayPhysicsSdkContract
        HoroNavigationCharacterAdapterPublicConsumer
        HoroExtensionAbiConformanceCliSupported
        HoroExtensionAbiConformanceCliIncompatible
        HoroExtensionAbiConformanceCliRequiresModule
        HoroGameplayRuntimeUiSdkContract
        APPEND PROPERTY LABELS ci-windows)
    set_property(TEST HoroNavigationBakeDiagnosticsPublicConsumer HoroNavigationCoordinatorPublicConsumer
        APPEND PROPERTY LABELS ci-navigation)
    set_property(TEST HoroNavigationCharacterAdapterPublicConsumer APPEND PROPERTY LABELS ci-navigation)

    # Catch tests receive coverage labels during registration. Direct CTest
    # contracts use the same former gui/editor exclusion. Python tooling runs
    # once under coverage.py, rather than again inside the C++ coverage pass.
    get_property(direct_tests DIRECTORY PROPERTY TESTS)
    foreach(test IN LISTS direct_tests)
        if(HORO_CI_ISOLATE_TEST_EXECUTABLES)
            # Direct integration commands can compile SDKs or launch hosts.
            # Keep their existing process/filesystem assumptions serialized.
            set_property(TEST ${test} PROPERTY RUN_SERIAL TRUE)
        endif()
        get_test_property(${test} LABELS labels)
        if(NOT "${labels}" MATCHES "(^|;)(gui|editor)(;|$)" AND NOT test STREQUAL "HoroPythonToolingTests")
            set_property(TEST ${test} APPEND PROPERTY LABELS sonar-coverage)
        endif()
    endforeach()

    # Register the filtered run only for Sonar; regular GUI qualification uses
    # the existing discovered cases and must not execute them twice.
    if(HORO_CI_SONAR_COVERAGE AND TARGET HoroEditorUiAutomationTests)
        add_test(NAME HoroSonarEditorUiAutomationCoverage
            COMMAND HoroEditorUiAutomationTests "~[native]")
        set_tests_properties(HoroSonarEditorUiAutomationCoverage PROPERTIES
            LABELS "gui;editor;sonar-coverage" TIMEOUT 120 RUN_SERIAL TRUE)
    endif()
endfunction()
