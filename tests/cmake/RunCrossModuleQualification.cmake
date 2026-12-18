# Run from a configured desktop test build with cmake -P <source>/tests/cmake/RunCrossModuleQualification.cmake.
cmake_minimum_required(VERSION 3.25)

if(NOT EXISTS "${CMAKE_CURRENT_BINARY_DIR}/CTestTestfile.cmake")
    message(FATAL_ERROR "Run from a configured Horo build with BUILD_TESTING=ON")
endif()

# Keep ownership with the existing binaries. Several issues exercise different cases in one suite.
set(suites
    HoroPackageApplicationTests HoroPackageLifecycleTests HoroPackageValidationTests # PKG-001
    HoroScriptModuleRuntimeAdapterTests HoroModuleScriptHeadlessTests HoroModuleScriptProductHostTests HoroModuleScriptCliTests # EXT-005
    HoroBackendOperationRegistryTests HoroBackendServiceRegistryTests # EXT-002
    HoroRenderBackendRegistryTests HoroShaderHotReloadHostTests
    HoroShaderHotReloadServiceTests HoroDirectionalShadowTests       # RND-011.8, RND-012.6
    HoroAnimationApiTests HoroSceneAnimationRuntimeTests HoroSceneAnimationRuntimeBindingTests # ANI-004.5
    HoroAudioMixerTests HoroAudioRealtimeSafetyHarnessTests HoroAudioWatchdogTests
    HoroAudioApiTests HoroAudioPlaybackTests HoroAudioVoiceRenderTests HoroAudioEditorPreviewTests HoroAudioCommandTests HoroMixerDocumentTests    # AUD-001, AUD-009.4
    HoroRuntimeUiDocumentTests HoroRuntimeUiElementTreeTests         # RUI-001
    HoroPhysicsTests HoroPhysicsStateCodecTests HoroPhysicsStateWorldTests # PHY-001, PHY-007.3, CHR-001/002/007.6/007.7
    HoroPhysicsStateHostLifecycleTests HoroPhysicsStateNativeTests
    HoroCharacterInputTests HoroCharacterSceneProductTests HoroCharacterSetupJourneyTests HoroSceneSourceTests
    HoroSceneRuntimeConversionTests HoroEditorPrefabCreationTests HoroEditorPrefabSourceCaptureTests
    HoroHierarchyEditSessionTests HoroSettingsModalPresentationTests
    HoroPrefabComponentProjectionTests HoroPrefabPhysicsGroupTests HoroCookedPrefabTests HoroPrefabTemplateCookTests
    HoroEditorPrefabApplyTests HoroEditorPrefabHierarchyTests HoroEditorPrefabDocumentSessionTests # PFB-003
    HoroPrefabSpawnServiceTests HoroPrefabPersistenceTests HoroPrefabTemplateProviderTests # PFB-004/005
    HoroProjectMigrationIntegrationTests HoroPrefabTests HoroPrefabSceneExpansionTests                     # PFB-001/002/003.9/008.3
    HoroPrefabTemplateCookGenerationTests HoroPrefabSceneCookHostTests # PFB-007.4
    HoroPrefabMetricsTests HoroPrefabReferenceCorpusTests HoroPrefabParserFuzzTests # PFB-008.2/5/6
    HoroPrefabProjectSettingsTests HoroPrefabProjectSettingsHostTests # PFB-006.12
    HoroNetworkTransportNullTests HoroNetworkRuntimeTests HoroNetworkApiTests # NET-001/002/003
    HoroNetworkDebuggerTests HoroGlobalDockNetworkPaneTests HoroPlayTopologyTests HoroPlayTopologyModalTests
    HoroNetworkChaosHarnessTests HoroNetworkModeHostIntegrationTests HoroNetworkStreamingInterestTests # NET-007/008
    HoroNavigationDataQualificationTests HoroNavigationProjectBakeSourceTests HoroNavigationRuntimeQualificationTests # NAV-002/003/004
    HoroAIFoundationQualificationTests                                # GAI-001
    HoroAITests HoroAINavigationTests HoroRuntimeSaveCaptureSnapshotTests
    HoroGameplayAiTests HoroPrefabAIGroupTests HoroSaveProfileProgressionTests
    HoroDestructionApiTests HoroDestructionReplicationTests
    HoroDestructionCellTests HoroDestructionRuntimeTests HoroDestructionSaveTests HoroDestructionApplicationTests # DFR-003/006
    HoroRuntimeSaveCloudRevisionMetadataTests HoroPlatformRequestTests # SAV-006, PLS-005
    HoroRuntimeSaveSessionTests HoroRuntimeSaveRestoreTransactionTests HoroSceneRuntimeSaveHandoffTests # SAV-004
    HoroEditorPlaySavePrefabTests HoroEditorPlaySaveHostTests HoroEditorPlaySaveCaptureTests HoroEditorPlaySaveRetirementTests
    HoroRuntimeSavedSceneBootstrapTests HoroRuntimeSaveCanonicalCodecTests HoroRuntimeSaveMigrationTests HoroRuntimeSaveArchiveReaderTests HoroSaveCliWorkflowTests
    HoroRuntimeSaveParticipantRegistryTests HoroRuntimeSaveTestCompositionsTests HoroRuntimeSaveOperationArbiterTests
    HoroRuntimeSaveSlotCommitTransactionTests HoroRuntimeSaveSlotIndexTests HoroRuntimeSaveSlotLifecycleTests
    HoroRuntimeSaveSlotRecoveryTests HoroRuntimeSaveRepositoryTests HoroSaveRepositoryStorageTests
    HoroRuntimeSaveStoragePolicyTests HoroRuntimeSaveRootResolverTests HoroRuntimeSaveDiagnosticsTests
    HoroRuntimeSaveOperationTests HoroRuntimeSaveStorageQualificationTests HoroRuntimeSaveTelemetryTests # SAV-001/003/007.11
    HoroNavigationCharacterAdapterTests HoroWorldStreamingPreviewTests
    HoroWorldCookIntegrationTests HoroRuntimeSceneTests # WST-004/005, NAV-005
    HoroWorldStreamingTests HoroRuntimeSceneCellPayloadTests         # WST-003/005
    HoroCinematicModelTests HoroSequenceReplay HoroCinematicPropertyIntegrationTests HoroCinematicVfxIntegrationTests HoroCameraCutEditorIntegrationTests
    HoroSourceFileOpenServiceTests HoroEditorSequenceDocumentViewTests HoroEditorWorkspaceControllerTests
    HoroEditorViewportModelTests HoroSceneDocumentTests
    HoroAssetRegistryTests HoroAssetBrowserInteractionSessionTests HoroAssetBrowserViewTests
    HoroEditorLocalizationServiceTests HoroEditorLocalizationIntegrationTests
    HoroCameraCutRuntimeTests HoroCinematicRuntimeTests HoroEditorSequenceTimelineTests # CIN-003/004/005
    HoroGameplayVfxPipelineTests HoroGameplayVfxHostCommitTests HoroGameplayVfxConfiguredHostTests
    HoroVfxGpuReflectionTests
    HoroVfxApiTests HoroGpuParticleSimulatorTests HoroVfxGpuGraphTests HoroVfxGpuSimulationTests HoroVfxRenderExtractionTests HoroVfxRenderFrontendIntegrationTests # VFX-003/004/004.3
    HoroTerrainResidencyTests HoroTerrainFoliageClusterTests # TRF-002
    HoroTerrainSculptProducerTests HoroTerrainAssetHostTests HoroTerrainWorkspaceTests # TRF-006.3
)
load_cache("${CMAKE_CURRENT_BINARY_DIR}" READ_WITH_PREFIX configured_
    HORO_BUILD_RENDER_OPENGL HORO_BUILD_NETWORK_GNS HORO_BUILD_NAVIGATION_RECAST_DETOUR)
if(configured_HORO_BUILD_NAVIGATION_RECAST_DETOUR)
    list(APPEND suites HoroNavigationBakeServiceTests HoroNavigationAssetLoadingTests HoroNavigationAssetDataQualificationTests) # NAV-003/005
endif()
# The injected OpenGL dispatch tests exercise VFX bindings without requiring a display.
if(configured_HORO_BUILD_RENDER_OPENGL)
    list(APPEND suites HoroRenderOpenGLTests)
endif()

set(config_args)
set(test_args)
if(CONFIG)
    list(APPEND config_args --config "${CONFIG}")
    list(APPEND test_args -C "${CONFIG}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --build . ${config_args} --target HoroReferenceExtensionQualification ${suites}
                COMMAND_ERROR_IS_FATAL ANY)

# The Save CLI workflow builds the product used by these launch and shutdown cases.
list(APPEND suites HoroNetworkStandaloneProductLaunch HoroNetworkGameplayPurposeRequiresAuthority
     HoroNetworkInvalidProductMode HoroNetworkInvalidProductFrames HoroNetworkInvalidProductEndpoint)
if(UNIX)
    list(APPEND suites HoroNetworkProductInterrupt)
endif()
if(configured_HORO_BUILD_NETWORK_GNS)
    list(APPEND suites HoroNetworkDedicatedProductLaunch HoroNetworkClientProductLaunch HoroNetworkListenProductLaunch)
else()
    list(APPEND suites HoroNetworkUnsupportedProductMode)
endif()

# The reference target stages the SDK tools and activation hosts used by the source-free projects.
list(APPEND suites HoroExtensionAbiCConsumer HoroExtensionSdkExternalConsumerTest HoroExtensionSdkReconfigureTest
     HoroExtensionScaffoldsTest HoroExtensionAuthorCiTest HoroReferenceExtensionExamplesTest
     HoroNativeExtensionServiceTests HoroNativeExtensionServiceOffLaneRetentionTests HoroAudioCallbackLockPolicyTest)
foreach(ending IN ITEMS LF CRLF)
    foreach(autocrlf IN ITEMS true false)
        list(APPEND suites HoroZepViewportPatch-${ending}-${autocrlf})
    endforeach()
endforeach()
list(JOIN suites "|" alternatives)
list(APPEND test_args -R "^(${alternatives})(::|$)" --no-tests=error)
execute_process(COMMAND "${CMAKE_CTEST_COMMAND}" ${test_args} --show-only
                OUTPUT_VARIABLE discovery COMMAND_ERROR_IS_FATAL ANY)
foreach(suite IN LISTS suites)
    if(NOT discovery MATCHES "#[0-9]+: ${suite}(::|[\r\n])")
        message(FATAL_ERROR "No tests discovered for ${suite}")
    endif()
endforeach()
execute_process(COMMAND "${CMAKE_CTEST_COMMAND}" ${test_args} --output-on-failure --output-junit cross-module-results.xml
                COMMAND_ERROR_IS_FATAL ANY)
