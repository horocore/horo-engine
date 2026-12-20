include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/HoroEditorDockBoundary.cmake")

horo_configure_target_header_boundary(HoroRuntimeConsole PUBLIC_HEADERS
    Horo/Debug/ConsoleConfiguration.h
    Horo/Debug/OverlaySource.h
    Horo/Debug/CommandRegistry.h
    Horo/Debug/CommandExecutor.h
    Horo/Debug/ConsoleVariable.h
    Horo/Debug/ConsoleVariableSet.h
    Horo/Debug/ConsoleBuiltins.h
)
horo_configure_target_header_boundary(HoroRuntimeConsoleStartup PUBLIC_HEADERS
    Horo/Debug/ConsoleStartup.h
    Horo/Debug/ConsoleStartupExecution.h
)
horo_configure_target_header_boundary(HoroRuntimeConsoleUi PUBLIC_HEADERS
    Horo/Debug/ConsolePresentation.h
    Horo/Debug/OverlayLayout.h
)
horo_configure_target_header_boundary(HoroRuntimeConsoleDefaults PUBLIC_HEADERS
    Horo/Debug/ConsoleProduct.h
    Horo/Debug/ConsoleTelemetryBindings.h
    Horo/Debug/ConsoleSupportBindings.h
)
horo_configure_target_header_boundary(HoroRuntimeConsoleScene PUBLIC_HEADERS
    Horo/Debug/ConsoleSceneBindings.h
)

horo_configure_target_header_boundary(HoroSceneIdentity PUBLIC_HEADERS
    Horo/Runtime/Scene/EntityIdentity.h
    Horo/Runtime/Scene/SceneIdentity.h
    Horo/Scene/SceneObjectId.h
)

horo_configure_target_header_boundary(HoroSceneSourceModel PUBLIC_HEADERS
    Horo/Scene/SceneSourceDocument.h
    Horo/Scene/SceneSourceModel.h
)
horo_configure_target_header_boundary(HoroSceneSource PUBLIC_HEADERS
    Horo/Scene/SceneSource.h
)
horo_configure_target_header_boundary(HoroSceneTriggerBinding PUBLIC_HEADERS Horo/Scene/TriggerVolumeBinding.h)
horo_configure_target_header_boundary(HoroScenePrefabProjection PUBLIC_HEADERS
    Horo/Scene/ScenePrefabProjection.h
)
horo_configure_target_header_boundary(HoroScenePrefabProjectionModel PUBLIC_HEADERS
    Horo/Scene/ScenePrefabProjectionModel.h
)
horo_configure_target_header_boundary(HoroPrefabComponentProjection PUBLIC_HEADERS
    Horo/Scene/PrefabComponentProjection.h
)
horo_configure_target_header_boundary(HoroSceneRuntimeConversion PUBLIC_HEADERS
    Horo/Scene/SceneRuntimeConversion.h
    Horo/Scene/ScenePrefabExpansionOwner.h
)
horo_configure_target_header_boundary(HoroSceneCook PUBLIC_HEADERS
    Horo/Scene/CookedSceneDefinition.h
)

# Public header ownership is intentionally explicit. Adding a header under
# include/Horo requires assigning it to exactly one production target here.
if(NOT CMAKE_SCRIPT_MODE_FILE)
    message(STATUS "Configuring target-specific public header boundaries")
endif()

horo_configure_target_header_boundary(HoroCaptionTransport PUBLIC_HEADERS
    Horo/Accessibility/CaptionTransport.h
)

horo_configure_target_header_boundary(HoroVisualAccessibility PUBLIC_HEADERS
    Horo/Accessibility/VisualAccessibility.h
    Horo/Accessibility/VisualSafety.h
    Horo/Accessibility/Contrast.h
)

horo_configure_target_header_boundary(HoroGameplayAccessibility PUBLIC_HEADERS
    Horo/Gameplay/GameplayAccessibility.h
)

horo_configure_target_header_boundary(HoroPlatformAccessibility PUBLIC_HEADERS
    Horo/Platform/AccessibilityBridge.h
    Horo/Platform/AccessibilitySettings.h
)

horo_configure_target_header_boundary(HoroFoundationCore PUBLIC_HEADERS
    Horo/Foundation/Assertions.h
    Horo/Foundation/CancellationToken.h
    Horo/Foundation/DataBus.h
    Horo/Foundation/EditorEventTypes.h
    Horo/Foundation/Diagnostics.h
    Horo/Foundation/Diagnostics/OperationHistory.h
    Horo/Foundation/ErrorCode.h
    Horo/Foundation/Handles.h
    Horo/Foundation/Logging/LogContext.h
    Horo/Foundation/Logging/LogLevel.h
    Horo/Foundation/Logging/Logger.h
    Horo/Foundation/Logging/StructuredLogStore.h
    Horo/Foundation/OperationId.h
    Horo/Foundation/OperationSnapshot.h
    Horo/Foundation/OperationStore.h
    Horo/Foundation/OperationTypes.h
    Horo/Foundation/ProcessDataImport.h
    Horo/Foundation/Result.h
    Horo/Foundation/Sha256.h
    Horo/Foundation/StableHash.h
    Horo/Foundation/StableIdentity.h
    Horo/Foundation/StrongId.h
    Horo/Foundation/Telemetry/Operation.h
    Horo/Foundation/Telemetry/Telemetry.h
    Horo/Foundation/Time.h
    Horo/Foundation/TransparentString.h
    Horo/Foundation/FiniteDecimal.h
    Horo/Foundation/Utf8.h
    Horo/Math/SceneMath.h
    Horo/Math/SceneVector.h
    Horo/Math/WorldCoordinate64.h
)

horo_configure_target_header_boundary(HoroFoundation PUBLIC_HEADERS
    Horo/Foundation/FoundationErrorDomains.h
    Horo/Foundation/AssetCookTargetId.h
    Horo/Foundation/BorrowedCallbackContext.h
    Horo/Foundation/BuildOutputStore.h
    Horo/Foundation/Configuration.h
    Horo/Foundation/ConfigurationRevision.h
    Horo/Foundation/CredentialReference.h
    Horo/Foundation/Diagnostics/DiagnosticBundle.h
    Horo/Foundation/DiagnosticsEngine.h
    Horo/Foundation/ErrorCodeRegistry.h
    Horo/Foundation/ValidationResult.h
    Horo/Foundation/ImmutableFileStorage.h
    Horo/Foundation/JobAdmission.h
    Horo/Foundation/JobHandle.h
    Horo/Foundation/JobSystem.h
    Horo/Foundation/MathUtils.h
    Horo/Foundation/ModuleDescriptor.h
    Horo/Foundation/ModuleHost.h
    Horo/Foundation/ProcessEvents.h
    Horo/Foundation/PathUtils.h
    Horo/Foundation/Paths.h
    Horo/Foundation/Platform.h # PlatformHostServices stays Foundation-owned; online providers use a separate namespace.
    Horo/Foundation/Progress.h
    Horo/Foundation/String.h
)

horo_configure_target_header_boundary(HoroSecurityEnvelope PUBLIC_HEADERS
    Horo/Security/ArtifactSignatureEnvelope.h
)

horo_configure_target_header_boundary(HoroSecureMemory PUBLIC_HEADERS Horo/Security/SecureMemory.h)
horo_configure_target_header_boundary(HoroAgentPolicy PUBLIC_HEADERS Horo/Security/AgentPolicy.h)

horo_configure_target_header_boundary(HoroSecurityCore PUBLIC_HEADERS
    Horo/Security/ArtifactSignature.h
    Horo/Security/CredentialStore.h
    Horo/Security/SecurityErrors.h
)
horo_configure_target_header_boundary(HoroSecurity)

horo_configure_target_header_boundary(HoroCliHost PUBLIC_HEADERS
    Horo/Cli/CliCommandDescriptor.h
    Horo/Cli/CliCommandRegistry.h
    Horo/Cli/CliDispatcher.h
    Horo/Cli/CliErrors.h
    Horo/Cli/CliOptionParser.h
        Horo/Cli/CliOutputPresenter.h
)

horo_configure_target_header_boundary(HoroMcpSession PUBLIC_HEADERS
    Horo/Mcp/McpAuthorization.h
    Horo/Mcp/McpErrors.h
    Horo/Mcp/McpSession.h
    Horo/Mcp/McpInProcessAdapter.h
    Horo/Mcp/McpLocalTransport.h
)

horo_configure_target_header_boundary(HoroMcpRegistry PUBLIC_HEADERS
    Horo/Mcp/McpToolRegistry.h
)

horo_configure_target_header_boundary(HoroProjectReadFilesApi PUBLIC_HEADERS Horo/Platform/ProjectReadFiles.h)
horo_configure_target_header_boundary(HoroPlatformProjectReadFiles PUBLIC_HEADERS Horo/Platform/NativeProjectReadFiles.h)
horo_configure_target_header_boundary(HoroPlatformImmutableFileStorage PUBLIC_HEADERS Horo/Platform/NativeImmutableFileStorage.h)
horo_configure_target_header_boundary(HoroPlatformProjectIo PUBLIC_HEADERS Horo/Platform/NativeProjectIoOwners.h)
horo_configure_target_header_boundary(HoroProjectCodeQuery PUBLIC_HEADERS
    Horo/Application/ProjectCodeQuery.h
    Horo/Application/CodeQueryStoreProviders.h)
horo_configure_target_header_boundary(HoroMcpProjectCodeQuery PUBLIC_HEADERS Horo/Mcp/ProjectCodeQueryTools.h)
horo_configure_target_header_boundary(HoroSourceDocumentCodeQuery PUBLIC_HEADERS Horo/Editor/SourceDocumentCodeQuery.h)
horo_configure_target_header_boundary(HoroEditorWorkspaceReadSources PUBLIC_HEADERS Horo/Editor/WorkspaceReadSources.h)

horo_configure_target_header_boundary(HoroMcpController PUBLIC_HEADERS
    Horo/Mcp/McpController.h
)


horo_configure_target_header_boundary(HoroPlatformDesktop PUBLIC_HEADERS
    Horo/Platform/FileManager.h
)

horo_configure_target_header_boundary(HoroPlatformFileStorage PUBLIC_HEADERS
    Horo/Platform/ConfigurationFileStore.h
    Horo/Platform/NativePublicationFileSystem.h
    Horo/Platform/NativeFileSystemErrors.h
)
horo_configure_target_header_boundary(HoroPlatformProcess PUBLIC_HEADERS Horo/Platform/ExternalProcess.h)
horo_configure_target_header_boundary(HoroPlatformProcessContract PUBLIC_HEADERS Horo/Platform/ExternalProcessContract.h)
horo_configure_target_header_boundary(HoroPlatformDynamicLibrary PUBLIC_HEADERS Horo/Platform/DynamicLibrary.h)
horo_configure_target_header_boundary(HoroPlatformErrors PUBLIC_HEADERS Horo/Platform/PlatformErrors.h)
horo_configure_target_header_boundary(HoroPlatform PUBLIC_HEADERS
    Horo/Platform/AndroidLifecycle.h
    Horo/Platform/AndroidStorage.h
    Horo/Platform/NativeCredentialBackend.h
    Horo/Platform/SecureRandom.h
)

horo_configure_target_header_boundary(HoroPlatformServices PUBLIC_HEADERS
    Horo/PlatformServices/PlatformDiagnostics.h
    Horo/PlatformServices/AchievementDefinitionRegistry.h
    Horo/PlatformServices/PlatformCloudObjects.h
    Horo/PlatformServices/PlatformAchievementCoordinator.h
    Horo/PlatformServices/PlatformOfflineQueue.h
    Horo/PlatformServices/PlatformOfflineQueueErrors.h
    Horo/PlatformServices/PlatformDefinitionRegistries.h
    Horo/PlatformServices/PlatformPresenceCoordinator.h
    Horo/PlatformServices/PlatformFriendsCoordinator.h
    Horo/PlatformServices/PlatformOfflineQueueStorage.h
    Horo/PlatformServices/PlatformProgressionIdempotency.h
    Horo/PlatformServices/PlatformProgressionCoalescer.h
    Horo/PlatformServices/PlatformProgressionReplay.h
    Horo/PlatformServices/PlatformProjectConfiguration.h
    Horo/PlatformServices/PlatformProjectSettings.h
    Horo/PlatformServices/PlatformProviderManifestCook.h
    Horo/PlatformServices/PlatformRequest.h
    Horo/PlatformServices/PlatformRequestErrors.h
    Horo/PlatformServices/PlatformServiceErrors.h
    Horo/PlatformServices/PlatformServiceInterfaces.h
    Horo/PlatformServices/PlatformServicesBackend.h
    Horo/PlatformServices/PlatformServicesFrontend.h
    Horo/PlatformServices/PlatformServicesComposition.h
    Horo/PlatformServices/PlatformSessionObserver.h
    Horo/PlatformServices/PlatformSessionBinding.h
    Horo/PlatformServices/PlatformStatCacheCoordinator.h
    Horo/PlatformServices/PlatformStableIdRegistry.h
    Horo/PlatformServices/PlatformUserSession.h
)

horo_configure_target_header_boundary(HoroPlatformServicesAuthoring PUBLIC_HEADERS
    Horo/Application/PlatformServicesAuthoring.h
    Horo/Application/PlatformServicesDefinitionCodec.h
    Horo/Application/PlatformServicesProjectSources.h
    Horo/Application/PlatformServicesProjectCook.h
)

horo_configure_target_header_boundary(HoroProgressionApplication PUBLIC_HEADERS
    Horo/Application/ProgressionUseCases.h
)

horo_configure_target_header_boundary(HoroPlatformServicesExtension PUBLIC_HEADERS
    Horo/PlatformServices/PlatformProviderAdmission.h
)

horo_configure_target_header_boundary(HoroProjectVersion PUBLIC_HEADERS
    Horo/Application/ProjectCompatibilityStatus.h
    Horo/Application/ProjectVersion.h)

horo_configure_target_header_boundary(HoroReleaseVerification PUBLIC_HEADERS
    Horo/Release/DistributionModel.h
    Horo/Release/ReleaseArtifactManifest.h
    Horo/Release/ReleaseCandidateVerification.h
    Horo/Release/ReleaseChecksums.h
    Horo/Release/ReleaseErrors.h
    Horo/Release/ReleaseJobTracker.h
    Horo/Release/ReleaseProfile.h
    Horo/Release/ReleasePreflight.h
    Horo/Release/ReleaseVersion.h
)
horo_configure_target_header_boundary(HoroProjectCompatibility PUBLIC_HEADERS
    Horo/Application/ProjectErrorDomain.h
    Horo/Application/ProjectCompatibility.h
    Horo/Application/ProjectSourceDocument.h
    Horo/Application/ProjectMigrationErrors.h
)
horo_configure_target_header_boundary(HoroProjectMigrationCore PUBLIC_HEADERS Horo/Application/ProjectMigration.h)
horo_configure_target_header_boundary(HoroApplication PUBLIC_HEADERS Horo/Application/HostObservability.h)
horo_configure_target_header_boundary(HoroReleaseBuild PUBLIC_HEADERS
    Horo/Release/ReleaseBuildProvenance.h
    Horo/Release/ReleasePipelineExecutor.h
    Horo/Release/ReleasePackageProducer.h
    Horo/Release/ReleasePublication.h
    Horo/Release/ReleaseSigningBoundary.h
    Horo/Release/ReleaseTargetMatrix.h
)
horo_configure_target_header_boundary(HoroNavigationProjectSettings PUBLIC_HEADERS
    Horo/Application/NavigationProjectSettings.h
    Horo/Application/NavigationProjectSettingsStore.h
)
horo_configure_target_header_boundary(HoroProjectAiSettings PUBLIC_HEADERS Horo/Application/ProjectAiSettings.h)
horo_configure_target_header_boundary(HoroProjectNetworkSettings PUBLIC_HEADERS Horo/Application/ProjectNetworkSettings.h)
horo_configure_target_header_boundary(HoroPrefabProjectSettings PUBLIC_HEADERS
    Horo/Application/PrefabProjectSettings.h
)
horo_configure_target_header_boundary(HoroReleaseGitHub PUBLIC_HEADERS
    Horo/Release/GitHubReleasePublication.h
)
horo_configure_target_header_boundary(HoroReleaseGitHubCli PUBLIC_HEADERS
    Horo/Release/GitHubReleaseCliClient.h
)
horo_configure_target_header_boundary(HoroUpdateManifest PUBLIC_HEADERS
    Horo/Release/UpdateManifest.h
    Horo/Release/UpdateManifestErrors.h
    Horo/Release/UpdateTrustRoot.h
)
horo_configure_target_header_boundary(HoroUpdateDiscovery PUBLIC_HEADERS
    Horo/Release/UpdateDiscovery.h
    Horo/Release/UpdateDiscoveryErrors.h
)
horo_configure_target_header_boundary(HoroUpdateTransfer PUBLIC_HEADERS
    Horo/Release/UpdateArchiveIndex.h
    Horo/Release/UpdateStagedTree.h
    Horo/Release/UpdateFileDelta.h
    Horo/Release/UpdateTransferCheckpointStore.h
    Horo/Release/UpdateTransfer.h
    Horo/Release/UpdateTransferErrors.h
)
horo_configure_target_header_boundary(HoroUpdateDownload PUBLIC_HEADERS
    Horo/Release/UpdateDeltaStaging.h
    Horo/Release/UpdateDownloadSession.h
    Horo/Release/UpdateHttpDownload.h
    Horo/Release/UpdateStageReady.h
    Horo/Release/UpdateTarGzipStagingJob.h
    Horo/Release/UpdateZipPackageProducer.h
    Horo/Release/UpdateZipStagingJob.h
)
horo_configure_target_header_boundary(HoroUpdateOfflineSource PUBLIC_HEADERS
    Horo/Release/UpdateOfflineSource.h
    Horo/Release/UpdateOfflineSourceErrors.h
)
horo_configure_target_header_boundary(HoroUpdateActivation PUBLIC_HEADERS
    Horo/Release/BootstrapInstallation.h
    Horo/Release/BootstrapInstallationErrors.h
    Horo/Release/LinuxPortableBootstrapHost.h
    Horo/Release/ZipPortableBootstrapHost.h
    Horo/Release/UpdateActivation.h
    Horo/Release/UpdateActivationErrors.h
    Horo/Release/UpdateRollback.h
    Horo/Release/UpdateRollbackErrors.h
    Horo/Release/UpdateRetention.h
    Horo/Release/UpdateRetentionErrors.h
)
horo_configure_target_header_boundary(HoroUserStateMigration PUBLIC_HEADERS
    Horo/Release/UserStateMigration.h
    Horo/Release/UserStateMigrationErrors.h
)
horo_configure_target_header_boundary(HoroReleaseProcess PUBLIC_HEADERS
    Horo/Release/ReleaseCandidatePublisher.h
    Horo/Release/ReleaseProcess.h
)
horo_configure_target_header_boundary(HoroReleaseService PUBLIC_HEADERS
    Horo/Release/ReleaseService.h
    Horo/Release/ReleaseRunHistory.h
)
horo_configure_target_header_boundary(HoroPackageResolution PUBLIC_HEADERS
    Horo/Packages/PackageDependencyResolver.h
    Horo/Packages/PackageLockfile.h
)
# PackageCache carries neutral detached envelopes through its explicit SecurityEnvelope dependency; publisher authority stays separate.
horo_configure_target_header_boundary(HoroPackages PUBLIC_HEADERS
    Horo/Packages/PackageMigration.h
    Horo/Packages/PackageRequest.h
    Horo/Packages/PackagePath.h
    Horo/Packages/PackageArchive.h
    Horo/Packages/PackageCache.h
    Horo/Packages/PackageFileManifest.h
)
horo_configure_target_header_boundary(HoroPackageSecurity PUBLIC_HEADERS
    Horo/Packages/GameplaySourceLibrary.h
    Horo/Packages/PackageInstall.h
    Horo/Packages/PackageInstallErrors.h
    Horo/Packages/PackageRestore.h
    Horo/Packages/PackageRestoreErrors.h
    Horo/Packages/PackagePublisherVerification.h
)
horo_configure_target_header_boundary(HoroPackagePublisherEvidence PUBLIC_HEADERS
    Horo/Packages/PackagePublisherEvidence.h
    Horo/Packages/PackagePublisherVerificationErrors.h
)
horo_configure_target_header_boundary(HoroPackageActivationTypes PUBLIC_HEADERS
    Horo/Packages/PackageActivationTypes.h
    Horo/Packages/PackageLifecycleErrors.h
)
horo_configure_target_header_boundary(HoroPackageContentStagingInternal)
horo_configure_target_header_boundary(HoroPackageGameplayHost PUBLIC_HEADERS
    Horo/Packages/GameplayPackageModuleHost.h
)
# Package host configuration owns the optional neutral Extensions provider handoff;
# it must not expose Platform Services implementations or private SDK headers.
horo_configure_target_header_boundary(HoroPackageLifecycle PUBLIC_HEADERS
    Horo/Packages/PackageLifecycle.h
    Horo/Packages/PackageModuleHost.h
    Horo/Packages/NativePackageModuleHost.h
    Horo/Packages/ScriptPackageModuleHost.h
)
horo_configure_target_header_boundary(HoroProjectMigrations PUBLIC_HEADERS
    Horo/Application/PrefabSourceMigrationPlan.h
    Horo/Application/ProjectMigrationCatalog.h
    Horo/Editor/ProjectMigrationTransaction.h
    Horo/Editor/ProjectOpenPreflight.h
)
horo_configure_target_header_boundary(HoroSaveSceneContracts NO_PRIVATE_SOURCE_ROOT PUBLIC_HEADERS
    Horo/Runtime/Save/RestoreAggregatePublication.h
    Horo/Runtime/Save/SaveErrors.h
    Horo/Runtime/Save/SaveIdentity.h
    Horo/Runtime/Save/SaveParticipantRegistry.h
    Horo/Runtime/Save/SaveRestoreReferenceContext.h
    Horo/Runtime/Save/SavePublicationIdentity.h
)
horo_configure_target_header_boundary(HoroSaveApi PUBLIC_HEADERS Horo/Runtime/Save/SaveOperationSnapshot.h)
horo_configure_target_header_boundary(HoroRuntimeFrame PUBLIC_HEADERS
    Horo/Runtime/FrameScheduler.h
    Horo/Runtime/RuntimeDispatchEvidence.h
    Horo/Runtime/RuntimeSimulationTiming.h
    Horo/Runtime/RuntimeHost.h
    Horo/Runtime/RuntimeLifecycle.h
)
horo_configure_target_header_boundary(HoroSaveCanonicalData PUBLIC_HEADERS
    Horo/Runtime/Save/SaveArchiveMetadata.h
    Horo/Runtime/Save/SaveCanonicalCodec.h
    Horo/Runtime/Save/SaveReference.h
)
horo_configure_target_header_boundary(HoroRuntime PUBLIC_HEADERS
    Horo/Runtime/Save/SaveDiagnostics.h
    Horo/Runtime/Save/SaveTelemetry.h
    Horo/Runtime/Save/SaveRootResolver.h
    Horo/Runtime/Save/SaveFilesystemStorage.h
    Horo/Runtime/Save/SaveParticipation.h
    Horo/Runtime/Save/SaveCaptureSnapshot.h
    Horo/Runtime/Save/SaveWorldSnapshot.h
    Horo/Runtime/Save/SaveRestoreTransaction.h
    Horo/Runtime/Save/SaveGameplayCheckpoint.h
    Horo/Runtime/Save/SaveArchiveFraming.h
    Horo/Runtime/Save/SaveArchiveFinalization.h
    Horo/Runtime/Save/SaveArchiveContainerWriter.h
    Horo/Runtime/Save/SaveSceneCanonicalState.h
    Horo/Runtime/Save/SaveDeltaSnapshot.h
    Horo/Runtime/Save/SaveArchiveReader.h
    Horo/Runtime/Save/SaveArchiveProtection.h
    Horo/Runtime/Save/SaveArchiveAuthenticity.h
    Horo/Runtime/Save/SaveMigration.h
    Horo/Runtime/Save/SaveThumbnailArchive.h
    Horo/Runtime/Save/SaveThumbnailCapture.h
    Horo/Runtime/Save/SaveCloudRevisionMetadata.h
    Horo/Runtime/Save/SaveStorageAdapter.h
    Horo/Runtime/Save/SaveSlotCommitTransaction.h
    Horo/Runtime/Save/SaveSlotRetention.h
    Horo/Runtime/Save/SaveSlotLifecycle.h
    Horo/Runtime/Save/SaveSlotRecovery.h
    Horo/Runtime/Save/SaveStoragePolicy.h
    Horo/Runtime/Save/SaveOperation.h
    Horo/Runtime/Save/SaveOperationArbiter.h
    Horo/Runtime/Save/SaveShutdown.h
    Horo/Runtime/Save/SaveProjectPolicy.h
    Horo/Runtime/Save/SaveSafePointCoordinator.h
    Horo/Runtime/Save/SaveCaptureBarrier.h
    Horo/Runtime/Save/RuntimeSaveSession.h
)
horo_configure_target_header_boundary(HoroSaveCatalog PUBLIC_HEADERS
    Horo/Runtime/Save/SaveNamespace.h
    Horo/Runtime/Save/SaveSlotMetadata.h
    Horo/Runtime/Save/SaveSlotIndex.h
)
horo_configure_target_header_boundary(HoroSaveManagerProjection PUBLIC_HEADERS Horo/Runtime/Save/SaveManagerProjection.h)
horo_configure_target_header_boundary(HoroSaveInteraction PUBLIC_HEADERS
    Horo/Runtime/Save/SaveCommands.h
    Horo/Runtime/Save/SaveGameBrowser.h
)
horo_configure_target_header_boundary(HoroSaveAutomation PUBLIC_HEADERS
    Horo/Runtime/Save/SaveAutosaveScheduler.h
    Horo/Runtime/Save/SaveEventTriggers.h
)
horo_configure_target_header_boundary(HoroSaveRepositoryStorage PUBLIC_HEADERS
    Horo/Application/SaveRepositoryStorage.h)
horo_configure_target_header_boundary(HoroSaveRepository PUBLIC_HEADERS
    Horo/Runtime/Save/SaveRepository.h
    Horo/Runtime/Save/SaveRepositoryScope.h
    Horo/Runtime/Save/SaveRepositoryTimeline.h
    Horo/Runtime/Save/SaveRepositoryCell.h
    Horo/Runtime/Save/SaveRepositoryAccount.h
    Horo/Runtime/Save/SavePersistentEntity.h
)
horo_configure_target_header_boundary(HoroSaveTestCompositions PUBLIC_HEADERS
    Horo/Runtime/Save/SaveTestCompositions.h
)
horo_configure_target_header_boundary(HoroUiSceneContracts PUBLIC_HEADERS
    Horo/Runtime/Ui/UiCanvasAssetReference.h
    Horo/Runtime/Ui/UiErrors.h
    Horo/Runtime/Ui/UiIdentity.h
)
horo_configure_target_header_boundary(HoroUiAccessibilityTypes PUBLIC_HEADERS
    Horo/Runtime/Ui/UiAccessibilityTypes.h
)
horo_configure_target_header_boundary(HoroUiPaintResources PUBLIC_HEADERS
    Horo/Runtime/Ui/UiAssetDependency.h
    Horo/Runtime/Ui/UiCanvasSpace.h
    Horo/Runtime/Ui/UiCpuWorkStatistics.h
    Horo/Runtime/Ui/UiImageResource.h
    Horo/Runtime/Ui/UiLogicalGeometry.h
    Horo/Runtime/Ui/UiPaintSnapshot.h
    Horo/Runtime/Ui/UiRenderGeometry.h
    Horo/Runtime/Ui/UiVisualIndicators.h
    Horo/Runtime/Ui/UiVisualState.h
)
horo_configure_target_header_boundary(HoroRuntimeUiCore PUBLIC_HEADERS
        Horo/Runtime/Ui/RuntimeUiClient.h
        Horo/Runtime/Ui/RuntimeUiService.h
    Horo/Runtime/Ui/UiAccessibility.h
    Horo/Runtime/Ui/UiAccessibilityChanges.h
    Horo/Runtime/Ui/UiAccessibilityReview.h
      Horo/Runtime/Ui/UiCaptions.h
      Horo/Runtime/Ui/UiCaptionRenderer.h
      Horo/Runtime/Ui/UiCaptionSettings.h
      Horo/Runtime/Ui/UiVisualAccessibility.h
    Horo/Runtime/Ui/UiBinding.h
    Horo/Runtime/Ui/UiBindingStore.h
    Horo/Runtime/Ui/UiLocalization.h
    Horo/Runtime/Ui/UiElementPresentation.h
    Horo/Runtime/Ui/UiPresentationProfiles.h
    Horo/Runtime/Ui/UiLayoutWork.h
    Horo/Runtime/Ui/UiLayoutInspector.h
    Horo/Runtime/Ui/UiElementCatalog.h
    Horo/Runtime/Ui/UiDocument.h
    Horo/Runtime/Ui/UiAssetLoading.h
    Horo/Runtime/Ui/UiSceneReconciliation.h
    Horo/Runtime/Ui/UiHotReload.h
    Horo/Runtime/Ui/UiOverlayLifecycle.h
    Horo/Runtime/Ui/UiHudAssociation.h
    Horo/Runtime/Ui/UiDocumentSerialization.h
    Horo/Runtime/Ui/UiDiagnostics.h
    Horo/Runtime/Ui/UiElementTree.h
    Horo/Runtime/Ui/UiEventDispatch.h
    Horo/Runtime/Ui/UiPointerCapture.h
    Horo/Runtime/Ui/UiPointerInteraction.h
    Horo/Runtime/Ui/UiActions.h
    Horo/Runtime/Ui/UiAnimationClock.h
    Horo/Runtime/Ui/UiAnimationTimeline.h
    Horo/Runtime/Ui/UiAnimationTracks.h
    Horo/Runtime/Ui/UiAnimationOwner.h
    Horo/Runtime/Ui/UiAsyncActions.h
    Horo/Runtime/Ui/UiFeedback.h
    Horo/Runtime/Ui/UiScreenStack.h
    Horo/Runtime/Ui/UiScreenTransition.h
    Horo/Runtime/Ui/UiRouteStack.h
    Horo/Runtime/Ui/UiFocusGraph.h
    Horo/Runtime/Ui/UiControls.h
    Horo/Runtime/Ui/UiLayout.h
    Horo/Runtime/Ui/UiLayoutClipping.h
    Horo/Runtime/Ui/UiStyle.h
    Horo/Runtime/Ui/UiStyleAsset.h
    Horo/Runtime/Ui/UiTheme.h
    Horo/Runtime/Ui/UiHitTesting.h
    Horo/Runtime/Ui/UiRenderSnapshot.h
    Horo/Runtime/Ui/UiPresentationReceipt.h
    Horo/Runtime/Ui/UiTextEditing.h
)
horo_configure_target_header_boundary(HoroUiGlyphResources PUBLIC_HEADERS
    Horo/Runtime/Ui/UiFontFace.h
    Horo/Runtime/Ui/UiGlyphAtlas.h
    Horo/Runtime/Ui/UiTextScale.h
)
horo_configure_target_header_boundary(HoroRuntimeUi PUBLIC_HEADERS
    Horo/Runtime/Ui/UiTextLayout.h
    Horo/Runtime/Ui/UiTextShaping.h
    Horo/Runtime/Ui/UiTextUnicode.h
)
horo_configure_target_header_boundary(HoroUiTemplateGraph PUBLIC_HEADERS
    Horo/UiTemplates/UiTemplateDependencyGraph.h
    Horo/UiTemplates/UiTemplateErrors.h
)
horo_configure_target_header_boundary(HoroUiTemplateInstances PUBLIC_HEADERS
    Horo/UiTemplates/UiTemplateArtifact.h
    Horo/UiTemplates/UiTemplateSource.h
    Horo/UiTemplates/UiTemplateModel.h
    Horo/UiTemplates/UiTemplateCatalog.h
    Horo/UiTemplates/UiTemplateExpansion.h
    Horo/UiTemplates/UiTemplateDocumentOwner.h
)

horo_configure_target_header_boundary(HoroDecisionCookErrors PUBLIC_HEADERS Horo/Application/DecisionCookErrors.h)
horo_configure_target_header_boundary(HoroDecisionGraphSourceReader
    PUBLIC_HEADERS Horo/Application/DecisionGraphSourceReader.h)
horo_configure_target_header_boundary(HoroDecisionCookHost PUBLIC_HEADERS
    Horo/Application/BlackboardUsageReview.h
    Horo/Application/DecisionAssetCookHost.h)
horo_configure_target_header_boundary_from_manifest(HoroTerrainAuthoringApplication
    "${CMAKE_CURRENT_LIST_DIR}/public-headers/HoroTerrainAuthoringApplication.txt")
horo_configure_target_header_boundary(HoroProjectAssetImportApplication PUBLIC_HEADERS
    Horo/Application/ProjectAssetImportCommitter.h
    Horo/Application/VfxEffectImporter.h
    Horo/Application/VfxGraphSource.h
)
horo_configure_target_header_boundary(HoroProjectMutationGuard PUBLIC_HEADERS
    Horo/Editor/ProjectMutation.h
)
horo_configure_target_header_boundary(HoroUiTemplateHost PUBLIC_HEADERS
    Horo/Application/UiTemplateHost.h
)
horo_configure_target_header_boundary(HoroPlayTopologyApplication PUBLIC_HEADERS
    Horo/Application/PlayTopology.h
    Horo/Application/PlayPreviewWorkspace.h
    Horo/Application/PlayPreviewSession.h
)

horo_configure_target_header_boundary(HoroNetworkTransportPackage PUBLIC_HEADERS
    Horo/Application/NetworkTransportPackage.h
)

horo_configure_target_header_boundary(HoroNetworkSchemaRelease PUBLIC_HEADERS
    Horo/Application/NetworkSchemaRelease.h
    Horo/Application/NetworkServerRelease.h
)

horo_configure_target_header_boundary(HoroNetworkDebuggerApplication PUBLIC_HEADERS
    Horo/Application/NetworkDebugger.h
)

horo_configure_target_header_boundary(HoroNetworkPreviewPreferences PUBLIC_HEADERS
    Horo/Network/NetworkPreviewPreferences.h
)
horo_configure_target_header_boundary(HoroNetworkProjectPolicy PUBLIC_HEADERS
    Horo/Network/NetworkAddress.h
    Horo/Network/NetworkErrors.h
    Horo/Network/NetworkHandles.h
    Horo/Network/NetworkProjectSettings.h
    Horo/Network/ProtocolIdentity.h
    Horo/Network/ReplicationDeclarationPolicy.h
    Horo/Network/ReplicationDescriptor.h
    Horo/Network/ReplicationDescriptorRegistry.h
    Horo/Network/ReplicationIdentity.h
    Horo/Network/TransportCapabilities.h
)
horo_configure_target_header_boundary(HoroNetworkApi PUBLIC_HEADERS
    Horo/Network/NetworkDebugger.h
    Horo/Network/MessageCodecRegistry.h
    Horo/Network/MessageDeliveryGate.h
    Horo/Network/MessageEnvelope.h
    Horo/Network/NetworkFailure.h
    Horo/Network/NetworkInputLimits.h
    Horo/Network/NetworkIoService.h
    Horo/Network/NetworkDiagnosticCapture.h
    Horo/Network/NetworkTrace.h
    Horo/Network/NetworkMetrics.h
    Horo/Network/NetworkMetricTransport.h
    Horo/Network/NetworkLifecycle.h
    Horo/Network/NetworkObjectIdentity.h
    Horo/Network/NetworkSchemaManifest.h
    Horo/Network/NetworkServiceDiscovery.h
    Horo/Network/NetworkTargetCapabilities.h
    Horo/Network/NetworkTransport.h
    Horo/Network/PacketBuffer.h
    Horo/Network/PacketQueue.h
    Horo/Network/ProtocolIdentityRegistry.h
    Horo/Network/ReplicationMetadataCapture.h
    Horo/Network/ReplicationSerializer.h
    Horo/Network/ReplicationRoles.h
    Horo/Network/RpcDescriptor.h
    Horo/Network/RpcDescriptorRegistry.h
    Horo/Network/TransportBudget.h
    Horo/Network/TransportBackendInstance.h
)
horo_configure_target_header_boundary(HoroNetworkTransportPolicy PUBLIC_HEADERS
    Horo/Network/TransportBackendComposition.h
)
horo_configure_target_header_boundary(HoroNetworkInputHistory PUBLIC_HEADERS
    Horo/Network/NetworkPredictionDiagnostics.h
    Horo/Network/NetworkInputHistory.h
)
horo_configure_target_header_boundary(HoroNetworkPhysicsPrediction PUBLIC_HEADERS
    Horo/Network/NetworkPhysicsPrediction.h
)
horo_configure_target_header_boundary(HoroNetworkHistoricalQuery PUBLIC_HEADERS
    Horo/Network/ServerHistoricalQuery.h
)
horo_configure_target_header_boundary(HoroNetworkStreamingInterest PUBLIC_HEADERS
    Horo/Network/StreamingInterest.h
)
horo_configure_target_header_boundary(HoroNetworkRuntime PUBLIC_HEADERS
    Horo/Network/AdmissionProtection.h
    Horo/Network/NetworkAdmissionController.h
    Horo/Network/InboundMessageDispatcher.h
    Horo/Network/NetworkModeComposition.h
    Horo/Network/NetworkWorldBinding.h
    Horo/Network/NetworkPrefabLifecycle.h
    Horo/Network/NetworkAuthoredScenePage.h
    Horo/Network/NetworkInitialStateStream.h
    Horo/Network/NetworkDiagnostics.h
    Horo/Network/AuthenticationSessionAdapter.h
    Horo/Network/HandshakeNegotiation.h
    Horo/Network/NetworkObjectMapping.h
    Horo/Network/NetworkTickAlignment.h
    Horo/Network/ReplicationInterest.h
    Horo/Network/RemotePresentationBuffer.h
    Horo/Network/SpatialInterest.h
    Horo/Network/ReplicationWorldBudget.h
    Horo/Network/ReplicationScheduler.h
    Horo/Network/InterestPolicy.h
    Horo/Network/ReplicationDormancy.h
    Horo/Network/LocalCorrectionPresentation.h
    Horo/Network/ReplicationInspection.h
    Horo/Network/PeerSessionLifecycle.h
    Horo/Network/NetworkGameSession.h
    Horo/Network/NetworkPlayerHandoff.h
    Horo/Network/NetworkPlayerRoster.h
    Horo/Network/ReplicationWorldLifecycle.h
    Horo/Network/ReplicationStateCapture.h
    Horo/Network/ReplicationStateCodec.h
    Horo/Network/ReplicationInboundApply.h
    Horo/Network/SceneReplicationApplyOwner.h
    Horo/Network/ReplicationSnapshotHistory.h
    Horo/Network/SceneReplicationCommitSource.h
    Horo/Network/RpcGameplayDispatch.h
)
horo_configure_target_header_boundary(HoroNetworkTransportNull PUBLIC_HEADERS
    Horo/Network/DeterministicTransport.h
)
horo_configure_target_header_boundary(HoroNetworkChaosHarness PUBLIC_HEADERS
    Horo/Network/NetworkChaosScenario.h
)

horo_configure_target_header_boundary(HoroGameplayTypeIdentity PUBLIC_HEADERS
    Horo/Gameplay/BehaviorInstanceId.h
    Horo/Gameplay/BehaviorTypeId.h
    Horo/Gameplay/ComponentTypeId.h
    Horo/Gameplay/GameplayTypeIdentityErrors.h
)
horo_configure_target_header_boundary(HoroGameplayAuthoringModel PUBLIC_HEADERS
    Horo/Gameplay/BehaviorComponent.h
    Horo/Gameplay/BehaviorDescriptor.h
    Horo/Gameplay/BehaviorField.h
    Horo/Gameplay/BehaviorTypes.h
    Horo/Gameplay/Component.h
    Horo/Gameplay/ComponentInspectionStatus.h
    Horo/Gameplay/ComponentRegistry.h
    Horo/Gameplay/SerializedComponent.h
    Horo/Gameplay/GameAsset.h
    Horo/Gameplay/GameAssetTypeRegistry.h
    Horo/Gameplay/GameplayErrors.h
)
horo_configure_target_header_boundary(HoroGameplaySceneContracts PUBLIC_HEADERS
    Horo/Gameplay/Behavior.h
    Horo/Gameplay/BehaviorRuntimeServiceBindings.h
    Horo/Gameplay/GameplayAssistPreferences.h
    Horo/Gameplay/GameplayInputAction.h
    Horo/Gameplay/GameplayPersistenceDeclaration.h
    Horo/Gameplay/GameplayQueryTests.h
    Horo/Gameplay/PersistenceSource.h
    Horo/Gameplay/PersistenceRegistration.h
    Horo/Gameplay/PersistenceInstallation.h
    Horo/Gameplay/GameServiceRegistry.h
    Horo/Gameplay/GameplayRegistration.h
)
horo_configure_target_header_boundary(HoroGameplayBuildFingerprint PUBLIC_HEADERS Horo/Gameplay/GameplayBuildFingerprint.h)
horo_configure_target_header_boundary(HoroGameplayApi PUBLIC_HEADERS
    Horo/Gameplay/NativeDecisionNode.h
    Horo/Gameplay/NativePerceptionSense.h
    Horo/Gameplay/GameEventRegistry.h
    Horo/Gameplay/BehaviorRestore.h
    Horo/Gameplay/GameModule.h
    Horo/Gameplay/ReplicationRegistration.h
    Horo/Gameplay/NativeBehavior.h
    Horo/Gameplay/SystemRegistry.h
)
horo_configure_target_header_boundary(HoroSceneCameraContract PUBLIC_HEADERS
    Horo/Runtime/Scene/CameraComponent.h Horo/Runtime/Scene/CameraProjection.h)
horo_configure_target_header_boundary(HoroSceneComponentValues PUBLIC_HEADERS
    Horo/Runtime/Scene/AudioSceneComponents.h Horo/Runtime/Scene/LightComponent.h
    Horo/Runtime/Scene/SceneComponents.h Horo/Runtime/Scene/TriggerVolumeComponent.h)
horo_configure_target_header_boundary(HoroSceneAuthoring PUBLIC_HEADERS
    Horo/Runtime/Scene/NavigationSceneComponents.h
    Horo/Scene/SceneObjectEditorState.h
)
horo_configure_target_header_boundary(HoroSceneColliderShapeContract PUBLIC_HEADERS Horo/Runtime/Scene/ColliderShapeType.h)
horo_configure_target_header_boundary(HoroScenePrimitiveValues PUBLIC_HEADERS
    Horo/Runtime/Scene/PrimitiveId.h
    Horo/Runtime/Scene/PrimitiveMeshDescriptor.h
    Horo/Runtime/Scene/PrimitiveMeshType.h
)
horo_configure_target_header_boundary(HoroScenePrimitiveCatalog PUBLIC_HEADERS Horo/Runtime/Scene/PrimitiveCatalog.h)
horo_configure_target_header_boundary(HoroRuntimeSceneDefinition PUBLIC_HEADERS
    Horo/Runtime/Scene/BuiltinSceneComponents.h
    Horo/Runtime/Scene/RuntimeSceneDefinition.h
)
horo_configure_target_header_boundary(HoroRuntimeSceneCore PUBLIC_HEADERS
    Horo/Runtime/Scene/RuntimeScene.h
    Horo/Runtime/Scene/RuntimeSceneView.h
    Horo/Runtime/Scene/SceneActivationParticipant.h
    Horo/Runtime/Scene/SceneStructuralParticipant.h
)
horo_configure_target_header_boundary(HoroRuntimeSceneService PUBLIC_HEADERS Horo/Runtime/Scene/SceneInstances.h)
horo_configure_target_header_boundary(HoroRuntimeScene PUBLIC_HEADERS
    Horo/Runtime/Scene/PersistentEntityIdentity.h
    Horo/Runtime/Scene/SaveableComponentState.h
    Horo/Runtime/Scene/RestoreReferenceGraph.h
    Horo/Runtime/Scene/SceneRestoreBundle.h
    Horo/Runtime/Scene/SavedSceneBootstrap.h
    Horo/Runtime/Scene/SaveContentRequirements.h
    Horo/Runtime/Scene/SaveContentReconciliation.h
    Horo/Runtime/Scene/SaveContentWorld.h
)
horo_configure_target_header_boundary(HoroGameplayNavigationIntegration PUBLIC_HEADERS
    Horo/Gameplay/GameplayFormation.h
    Horo/Gameplay/GameplayFormationMovement.h
    Horo/Gameplay/GameplayNavigationContext.h
)
horo_configure_target_header_boundary(HoroBehaviorRegistry PUBLIC_HEADERS Horo/Gameplay/BehaviorRegistry.h)
horo_configure_target_header_boundary(HoroGameplayRuntime PUBLIC_HEADERS
    Horo/Gameplay/SaveGameplayPersistence.h
    Horo/Gameplay/BehaviorRuntime.h
    Horo/Gameplay/BehaviorRuntimeRestore.h
    Horo/Gameplay/GameplayRegistrationRuntime.h
)
horo_configure_target_header_boundary(HoroGameplayVfxIntegration PUBLIC_HEADERS
    Horo/Gameplay/GameplayVfxBindingTable.h
    Horo/Gameplay/GameplayVfxContext.h
)
horo_configure_target_header_boundary(HoroGameplayVfxSceneIntegration PUBLIC_HEADERS
    Horo/Gameplay/GameplayVfxScene.h
)
horo_configure_target_header_boundary(HoroGameplayPerceptionIntegration PUBLIC_HEADERS
    Horo/Gameplay/PerceptionEventSource.h
)
horo_configure_target_header_boundary(HoroGameplayPhysicsIntegration PUBLIC_HEADERS
    Horo/Gameplay/GameplayPhysicsContext.h
)
horo_configure_target_header_boundary(HoroGameplayCharacterIntegration PUBLIC_HEADERS
    Horo/Gameplay/GameplayCharacterContext.h
)
horo_configure_target_header_boundary(HoroGameplayModuleHost PUBLIC_HEADERS
    Horo/Gameplay/GameModuleRetirement.h
    Horo/Gameplay/GameModuleHost.h
)
horo_configure_target_header_boundary(HoroGameplayBuildContracts PUBLIC_HEADERS
    Horo/Application/GameplayBuildContracts.h
)
horo_configure_target_header_boundary(HoroGameplayBuild PUBLIC_HEADERS
    Horo/Application/CompilerDiagnosticParser.h
    Horo/Application/GameplayBuildService.h
)
horo_configure_target_header_boundary(HoroGameplayBuildRequest PUBLIC_HEADERS
    Horo/Application/GameplayBuildRequest.h
)
horo_configure_target_header_boundary(HoroGameplayTestService PUBLIC_HEADERS
    Horo/Application/GameplayTestEnvironment.h
    Horo/Application/GameplayTestService.h
)
horo_configure_target_header_boundary(HoroShaderBuild PUBLIC_HEADERS
    Horo/Application/ShaderBuildService.h
)
horo_configure_target_header_boundary(HoroGameplayLua PUBLIC_HEADERS
    Horo/Gameplay/LuaPerceptionSense.h
    Horo/Gameplay/LuaDecisionNode.h
    Horo/Gameplay/LuaBehavior.h
)

horo_configure_target_header_boundary(HoroAssetIdentity PUBLIC_HEADERS
    Horo/Assets/AssetId.h
    Horo/Assets/AssetRegistryRevision.h
)
horo_configure_target_header_boundary_from_manifest(HoroAssetRegistrySnapshot
    "${CMAKE_CURRENT_LIST_DIR}/public-headers/HoroAssetRegistrySnapshot.txt")
horo_configure_target_header_boundary(HoroAssetSourcePublication PUBLIC_HEADERS
    Horo/Assets/AssetSourcePublication.h
)
horo_configure_target_header_boundary(HoroAssetSourceTypes PUBLIC_HEADERS
    Horo/Assets/AssetSourceIdentity.h
    Horo/Assets/AssetSourceTypes.h)
horo_configure_target_header_boundary(HoroAssetCatalog PUBLIC_HEADERS
    Horo/Assets/AssetErrorDomain.h
    Horo/Assets/NavMeshAssetType.h
    Horo/Assets/AssetDependency.h
    Horo/Assets/AssetCook.h
    Horo/Assets/AssetRegistry.h
    Horo/Assets/AssetRegistrySource.h
    Horo/Assets/CookCatalog.h
)
horo_configure_target_header_boundary(HoroAssetRuntime PUBLIC_HEADERS
    Horo/Assets/AssetArchive.h
    Horo/Assets/AssetChunkPlan.h
    Horo/Assets/AssetPayloadCache.h
    Horo/Assets/AssetPayloadLease.h
    Horo/Assets/AssetProvider.h
    Horo/Assets/MeshEditorPayload.h
)
horo_configure_target_header_boundary(HoroAssetCookCache PUBLIC_HEADERS
    Horo/Assets/AssetCookCache.h
)
horo_configure_target_header_boundary_from_manifest(HoroAssetCore
    "${CMAKE_CURRENT_LIST_DIR}/public-headers/HoroAssetCore.txt")
horo_configure_target_header_boundary(HoroAssetCookResultTypes PUBLIC_HEADERS Horo/Assets/AssetCookResult.h)
horo_configure_target_header_boundary_from_manifest(HoroAssetCookInputs
    "${CMAKE_CURRENT_LIST_DIR}/public-headers/HoroAssetCookInputs.txt")
horo_configure_target_header_boundary(HoroAssetPreviewContract PUBLIC_HEADERS
    Horo/Assets/AssetPreview.h
    Horo/Assets/AssetImportReason.h
)
horo_configure_target_header_boundary(HoroAssetImporterCatalog PUBLIC_HEADERS Horo/Assets/AssetImporter.h)
horo_configure_target_header_boundary(HoroAssetImportMetadata PUBLIC_HEADERS Horo/Assets/AssetImportMetadata.h)
horo_configure_target_header_boundary(HoroAssetPreviewService PUBLIC_HEADERS Horo/Assets/AssetPreviewService.h)
horo_configure_target_header_boundary(HoroAssetImportOperations PUBLIC_HEADERS
    Horo/Assets/AssetImportOperation.h
    Horo/Assets/AssetReimport.h
)
horo_configure_target_header_boundary(HoroBuiltinMeshImporters PUBLIC_HEADERS Horo/Assets/PreFracturedSource.h)
horo_configure_target_header_boundary(HoroAssets)
horo_configure_target_header_boundary(HoroAudioSceneModel PUBLIC_HEADERS
    Horo/Audio/AudioSpatialModel.h
    Horo/Audio/AudioErrors.h
    Horo/Audio/AudioIdentity.h
    Horo/Audio/AudioSoundReference.h
)
horo_configure_target_header_boundary(HoroAudioSceneExtraction PUBLIC_HEADERS
    Horo/Runtime/Scene/AudioSceneExtraction.h
)
# Stream replacement and diagnostic additions remain AudioApi contracts; the explicit
# AudioStreamingFactoryPublicContract consumer exercises them without private headers.
horo_configure_target_header_boundary(HoroAudioAuthoringModel PUBLIC_HEADERS
    Horo/Audio/AudioFormat.h
    Horo/Audio/MixerAssetSchema.h
)
horo_configure_target_header_boundary(HoroAudioApi PUBLIC_HEADERS
    Horo/Audio/AudioAssetSchema.h
    Horo/Audio/AudioBuildDiagnostics.h
    Horo/Audio/AudioBackendCapabilities.h
    Horo/Audio/AudioCallbackEvents.h
    Horo/Audio/AudioAcousticQuery.h
    Horo/Audio/AudioAcousticDebug.h
    Horo/Audio/AudioMiddlewareVoiceBudget.h
    Horo/Audio/AudioAcousticGeometry.h
    Horo/Audio/AudioAcousticBake.h
    Horo/Audio/AudioAcousticPaths.h
    Horo/Audio/AudioRoomTopology.h
    Horo/Audio/AudioRaycastOcclusion.h
    Horo/Audio/AudioAcousticMaterial.h
    Horo/Audio/AudioDeviceDiscovery.h
    Horo/Audio/AudioDeviceNegotiation.h
    Horo/Audio/AudioDeviceTiming.h
    Horo/Audio/AudioMediaFormatRegistry.h
    Horo/Audio/AudioPlanarBlock.h
    Horo/Audio/AudioFailureRecovery.h
    Horo/Audio/AudioConcurrencyGroup.h
    Horo/Audio/AudioVoiceAdmission.h
    Horo/Audio/AudioMiddlewareModel.h
    Horo/Audio/AudioFrontendFrame.h
    Horo/Audio/AudioVoiceStateMachine.h
    Horo/Audio/AudioVoiceTerminalReason.h
    Horo/Audio/AudioVoiceControls.h
    Horo/Audio/AudioResamplerPlan.h
    Horo/Audio/AudioPlaybackRequest.h
    Horo/Audio/AudioStreamDecoder.h
    Horo/Audio/AudioCodecProvider.h
    Horo/Audio/AudioStreamDecoderErrors.h
    Horo/Audio/AudioStreamingService.h
    Horo/Audio/AudioExtensionLifetime.h
)

horo_configure_target_header_boundary(HoroAudioImport PUBLIC_HEADERS
    Horo/Audio/AudioSourceImporter.h
)
# Schema v3 loop metadata and cook policy remain owned by the existing AudioCook surface.
horo_configure_target_header_boundary(HoroAudioCook PUBLIC_HEADERS
    Horo/Audio/AudioCookProfile.h
    Horo/Audio/AudioCooker.h
)
horo_configure_target_header_boundary(HoroAudioDsp PUBLIC_HEADERS
    Horo/Audio/AudioDSPNode.h
    Horo/Audio/CoreAudioDSPNode.h
    Horo/Audio/SidechainDuckNode.h
    Horo/Audio/AdvancedAudioDSPNode.h
    Horo/Audio/OfflineTimeStretch.h
    Horo/Audio/ConvolutionReverbNode.h
    Horo/Audio/AmbisonicDecoder.h
    Horo/Audio/AcousticReflectionRenderer.h
    Horo/Audio/SpatialVoiceProvider.h
    Horo/Audio/SpatialObjectOutput.h
    Horo/Audio/AudioSpatialProviderRegistry.h
    Horo/Audio/HrtfVoice.h
    Horo/Audio/SoundGeneratorCompiler.h
    Horo/Audio/GeneratorKernels.h
    Horo/Audio/SpatialVoiceDebug.h
    Horo/Audio/AlgorithmicReverbNode.h
    Horo/Audio/SpeakerLayoutConverter.h
    Horo/Audio/CoreStereoSpatialRenderer.h
    Horo/Audio/AudioResampler.h
)

# Resident playback and its explicit host-context lifetime opt-in share this boundary.
horo_configure_target_header_boundary(HoroAudioPlayback PUBLIC_HEADERS
    Horo/Audio/AudioVoicePlayback.h
    Horo/Audio/AudioMusicPlaylist.h
    Horo/Audio/AudioMusicStemGroup.h
    Horo/Audio/AudioRepeatedPlayback.h
)
# Voice retirement facts stay with the render owner; frontend snapshots copy them after detachment.
horo_configure_target_header_boundary(HoroAudioVoiceRender PUBLIC_HEADERS
    Horo/Audio/AudioVoiceRenderRuntime.h
    Horo/Audio/AudioDialogue.h
    Horo/Audio/GeneratorVoicePool.h
    Horo/Audio/AudioLocalizedVoiceTiming.h
)

horo_configure_target_header_boundary(HoroAudioSaveIntegration PUBLIC_HEADERS
    Horo/Audio/AudioSaveAdapter.h
)
horo_configure_target_header_boundary(HoroAudioFrontend PUBLIC_HEADERS
    Horo/Audio/AudioFrontend.h
    Horo/Audio/AudioSaveState.h
    Horo/Audio/AudioCinematic.h
)
horo_configure_target_header_boundary(HoroAudioMemory PUBLIC_HEADERS
    Horo/Audio/AudioMemory.h
)
horo_configure_target_header_boundary(HoroAudioMixer PUBLIC_HEADERS
    Horo/Audio/MixerSnapshot.h
    Horo/Audio/AudioAccessibilityMix.h
    Horo/Audio/AudioDSPPluginABI.h
    Horo/Audio/AudioDSPPluginRegistry.h
    Horo/Audio/EnvironmentReverb.h
    Horo/Audio/SpatialEnvironmentDebug.h
    Horo/Audio/AudioProjectSettings.h
    Horo/Audio/MixerGraphCompiler.h
)
horo_configure_target_header_boundary(HoroAudioCommands PUBLIC_HEADERS
    Horo/Audio/AudioClock.h
    Horo/Audio/AudioParameterAutomation.h
    Horo/Audio/AudioOutputPolicy.h
    Horo/Audio/AdaptiveMusicDefinition.h
    Horo/Audio/AdaptiveMusicCheckpoint.h
    Horo/Audio/AdaptiveMusicRemix.h
    Horo/Audio/AdaptiveMusicSequence.h
    Horo/Audio/AudioPlaybackEventBridge.h
    Horo/Audio/AudioMusicTransition.h
    Horo/Audio/AudioMusicClock.h
    Horo/Audio/AudioCommands.h
    Horo/Audio/AudioCommandBuffer.h
    Horo/Audio/AudioCommandStaging.h
    Horo/Audio/AudioEventQueue.h
    Horo/Audio/AudioFocusPolicy.h
    Horo/Audio/AudioLifecycleReconciler.h
    Horo/Audio/ScheduledAudioCommandBatch.h
    Horo/Audio/AudioZones.h
)
horo_configure_target_header_boundary(HoroAudioMetrics PUBLIC_HEADERS
    Horo/Audio/AudioMetricExtraction.h
    Horo/Audio/AudioProfilerCapture.h
    Horo/Audio/AudioMiddlewareStats.h
    Horo/Audio/AudioMetrics.h
)
horo_configure_target_header_boundary(HoroAndroidInputIntegration PUBLIC_HEADERS
    Horo/Platform/AndroidInput.h
)
horo_configure_target_header_boundary(HoroInputPresentation PUBLIC_HEADERS Horo/Runtime/InputPresentation.h)
horo_configure_target_header_boundary(HoroInput PUBLIC_HEADERS
    Horo/Runtime/Input.h
    Horo/Runtime/InputAccessibility.h
    Horo/Runtime/InputCollection.h
)
horo_configure_target_header_boundary(HoroPhysicsDiagnostics NO_PRIVATE_SOURCE_ROOT PUBLIC_HEADERS Horo/Physics/PhysicsErrors.h)
horo_configure_target_header_boundary(HoroPhysicsAuthoring PUBLIC_HEADERS
    Horo/Physics/PhysicsBodyDescriptor.h
    Horo/Physics/PhysicsContinuousCollision.h
    Horo/Physics/PhysicsIdentity.h
    Horo/Physics/PhysicsStepPolicy.h
    Horo/Physics/PhysicsWorldBudgets.h
    Horo/Physics/PhysicsDensityLimits.h
    Horo/Physics/PhysicsMaterialAsset.h
    Horo/Physics/PhysicsPose.h
    Horo/Physics/PhysicsShapeDescriptor.h
)
horo_configure_target_header_boundary(HoroPhysicsModel PUBLIC_HEADERS
    Horo/Physics/PhysicsCollisionSchema.h
    Horo/Physics/PhysicsWorldSimulationBinding.h
    Horo/Physics/SurfaceMaterial.h
    Horo/Physics/CharacterPolicies.h
    Horo/Runtime/Scene/CharacterSceneComponents.h
    Horo/Physics/PhysicsFilterIdentity.h
    Horo/Runtime/Scene/PhysicsColliderValues.h
    Horo/Runtime/Scene/PhysicsComponentIdentity.h
    Horo/Runtime/Scene/PhysicsSceneComponents.h
)
horo_configure_target_header_boundary(HoroPhysicsCollision PUBLIC_HEADERS
    Horo/Physics/PhysicsCollisionCooker.h
    Horo/Physics/PhysicsCompoundCook.h
    Horo/Physics/PhysicsConvexHullCook.h
    Horo/Physics/PhysicsCookedShapeCache.h
    Horo/Physics/PhysicsCookedShapeDescriptor.h
    Horo/Physics/PhysicsHeightFieldCook.h
    Horo/Physics/PhysicsTriangleMeshCook.h
)
horo_configure_target_header_boundary(HoroPhysics PUBLIC_HEADERS
    Horo/Physics/PhysicsStateSnapshot.h
    Horo/Physics/PhysicsStateConstruction.h
    Horo/Physics/PhysicsStateConstructionTypes.h
    Horo/Physics/PhysicsStateConstructionManifest.h
    Horo/Physics/CharacterEvents.h
    Horo/Physics/CharacterClearanceQuery.h
    Horo/Physics/CharacterCapability.h
    Horo/Physics/CharacterCommandPipeline.h
    Horo/Physics/CharacterControllerContracts.h
    Horo/Physics/CharacterState.h
    Horo/Physics/CharacterStateProjection.h
    Horo/Physics/CharacterDiagnostics.h
    Horo/Physics/CharacterDebugSnapshot.h
    Horo/Physics/CharacterMetrics.h
    Horo/Physics/CharacterErrors.h
    Horo/Physics/CharacterWorld.h
    Horo/Physics/CharacterWorldSettings.h
    Horo/Physics/PhysicsBodyDynamics.h
    Horo/Physics/PhysicsCapabilities.h
    Horo/Physics/PhysicsConstraintDescriptor.h
    Horo/Physics/PhysicsStaticTileAdmission.h
    Horo/Physics/PhysicsDebugSnapshot.h
    Horo/Physics/PhysicsDiagnostics.h
    Horo/Physics/PhysicsDeterminismPolicy.h
    Horo/Physics/PhysicsEvents.h
    Horo/Physics/PhysicsMetrics.h
    Horo/Physics/PhysicsMassProperties.h
    Horo/Physics/PhysicsQuery.h
    Horo/Physics/PhysicsQueryEventCapability.h
    Horo/Physics/PhysicsTransformAuthority.h
    Horo/Physics/PhysicsTickPipeline.h
    Horo/Physics/PhysicsWorld.h
    Horo/Physics/PhysicsWorldDescriptor.h
    Horo/Physics/PhysicsWorldSettings.h
)

horo_configure_target_header_boundary(HoroPhysicsSceneIntegration PUBLIC_HEADERS
    Horo/Physics/PhysicsCellAttachments.h
    Horo/Physics/PhysicsSceneActivation.h
)
horo_configure_target_header_boundary(HoroCharacterInput PUBLIC_HEADERS
    Horo/CharacterInput/DesiredMotionAdapter.h
)
horo_configure_target_header_boundary_from_manifest(HoroAISceneModel
    "${CMAKE_CURRENT_LIST_DIR}/public-headers/HoroAISceneModel.txt")
horo_configure_target_header_boundary(HoroAIInspectionTypes PUBLIC_HEADERS Horo/AI/AiAgentInspection.h)
horo_configure_target_header_boundary_from_manifest(HoroAI
    "${CMAKE_CURRENT_LIST_DIR}/public-headers/HoroAI.txt")
horo_configure_target_header_boundary(HoroAISceneIntegration PUBLIC_HEADERS
    Horo/AI/AIRuntimeCapability.h
    Horo/AI/AISceneActivation.h
    Horo/AI/AIScenePerceptionSource.h
    Horo/AI/PerceptionSpatialBroadphase.h
    Horo/AI/PerceptionSenseScene.h
    Horo/AI/EnvironmentQueryContexts.h
    Horo/AI/EnvironmentQueryGenerators.h
    Horo/AI/EnvironmentQueryExecution.h
    Horo/AI/EnvironmentQueryGameplay.h
    Horo/AI/DecisionQueryTask.h
    Horo/AI/EnvironmentQueryCache.h
    Horo/AI/EnvironmentQueryPerception.h
)
horo_configure_target_header_boundary(HoroAISaveIntegration PUBLIC_HEADERS
    Horo/AI/AISaveCapture.h
)
horo_configure_target_header_boundary(HoroAISightIntegration PUBLIC_HEADERS
    Horo/AI/PerceptionSight.h
    Horo/AI/EnvironmentQueryPhysics.h
)
horo_configure_target_header_boundary(HoroAINavigationIntegration PUBLIC_HEADERS
    Horo/AI/EnvironmentQueryNavigation.h
    Horo/AI/AINavigationIntentDispatch.h
    Horo/AI/AINavigationMovementTask.h
)
horo_configure_target_header_boundary(HoroAnimationEditorModel PUBLIC_HEADERS
    Horo/Editor/AnimationPreviewSession.h
)
horo_configure_target_header_boundary(HoroAnimationGraphSourceCodec PUBLIC_HEADERS
    Horo/Animation/AnimationGraphSource.h
)
horo_configure_target_header_boundary(HoroAnimationRuntime PUBLIC_HEADERS
    Horo/Animation/AnimationGraphInstance.h
    Horo/Animation/AnimationParameterCurve.h
)
horo_configure_target_header_boundary(HoroAnimationCookedAssets PUBLIC_HEADERS
    Horo/Animation/AnimationCookedAssets.h
)
horo_configure_target_header_boundary(HoroAnimationAssetSourceCodec PUBLIC_HEADERS
    Horo/Animation/AnimationAssetSource.h
)
horo_configure_target_header_boundary(HoroAnimationAssetCook PUBLIC_HEADERS
    Horo/Animation/AnimationAssetCook.h
)
horo_configure_target_header_boundary(HoroAnimationSceneIntegration PUBLIC_HEADERS
    Horo/Runtime/Scene/SceneAnimationRuntime.h
)
horo_configure_target_header_boundary(HoroGameplayAnimationApi PUBLIC_HEADERS
    Horo/Gameplay/GameplayAnimationContext.h
)
horo_configure_target_header_boundary(HoroGameplayAnimationScene PUBLIC_HEADERS
    Horo/Gameplay/GameplayAnimationScene.h
)
horo_configure_target_header_boundary(HoroAnimationSceneModel PUBLIC_HEADERS
    Horo/Animation/AnimationComponents.h
    Horo/Animation/AnimationErrors.h
    Horo/Animation/AnimationIdentity.h
)
horo_configure_target_header_boundary(HoroAnimationApi PUBLIC_HEADERS
    Horo/Animation/AnimationGraph.h
    Horo/Animation/AnimationGraphGameplay.h
    Horo/Animation/AnimationCompression.h
    Horo/Animation/AnimationClip.h
    Horo/Animation/PoseStorage.h
    Horo/Animation/SkeletonAsset.h
    Horo/Animation/SkeletalMeshSkinning.h
)
horo_configure_target_header_boundary(HoroPCG PUBLIC_HEADERS
    Horo/PCG/PCGNodeCatalog.h
    Horo/PCG/PCGPointGeneration.h
    Horo/PCG/PCGPointTransformation.h
    Horo/PCG/PCGPointFiltering.h
    Horo/PCG/PCGCpuEvaluator.h
    Horo/PCG/PCGCpuEvaluationLimits.h
    Horo/PCG/PCGCookedPlan.h
    Horo/PCG/PCGErrors.h
    Horo/PCG/PCGGenerationPlan.h
    Horo/PCG/PCGGraphAsset.h
    Horo/PCG/PCGGraphValidation.h
    Horo/PCG/PCGIdentity.h
    Horo/PCG/PCGPointSchema.h
    Horo/PCG/PCGPointCloudWorkspace.h
    Horo/PCG/PCGProvenance.h
    Horo/PCG/PCGSpatialSnapshot.h
    Horo/PCG/PCGRegistry.h
    Horo/PCG/PCGAsyncOperation.h
)
horo_configure_target_header_boundary(HoroPCGTerrainAdapter PUBLIC_HEADERS
    Horo/PCGTerrain/TerrainInputSnapshot.h
)
horo_configure_target_header_boundary(HoroVfxSimulationData PUBLIC_HEADERS
    Horo/Vfx/ParticleSimulationData.h
)
horo_configure_target_header_boundary(HoroVfxFrameContracts NO_PRIVATE_SOURCE_ROOT PUBLIC_HEADERS
    Horo/Vfx/VfxFrame.h
    Horo/Runtime/Render/GpuParticleLayout.h
    Horo/Runtime/Render/VfxGpuFrameValues.h
    Horo/Runtime/Render/RenderWorldSnapshot.h
)
horo_configure_target_header_boundary(HoroVfxSceneContracts PUBLIC_HEADERS
    Horo/Vfx/SceneVfxWorld.h
    Horo/Vfx/VfxErrors.h
    Horo/Vfx/VfxIdentity.h
)
horo_configure_target_header_boundary(HoroVfxApi PUBLIC_HEADERS
    Horo/Vfx/GpuParticleSimulator.h
    Horo/Vfx/CpuParticleBuffer.h
    Horo/Vfx/CpuParticleSimulator.h
    Horo/Vfx/CpuParticleSpawnPipeline.h
    Horo/Vfx/EffectInstancePool.h
    Horo/Vfx/ParticleSystemDescriptor.h
    Horo/Vfx/VfxQualityPolicy.h
    Horo/Vfx/VfxSpawnPreparation.h
    Horo/Vfx/VfxSpawnRequest.h
Horo/Vfx/VfxWorld.h
)
horo_configure_target_header_boundary(HoroDestructionApi PUBLIC_HEADERS
    Horo/Destruction/DestructionCanonicalState.h
    Horo/Destruction/DestructibleDescriptor.h
    Horo/Destruction/DestructionCommand.h
    Horo/Destruction/DestructionComposition.h
    Horo/Destruction/DestructionErrors.h
    Horo/Destruction/DestructionIdentity.h
    Horo/Destruction/DestructionRegistry.h
    Horo/Destruction/DestructionStateMachine.h
)
horo_configure_target_header_boundary(HoroDestructionCook PUBLIC_HEADERS
    Horo/Destruction/StructuralGraphCook.h
    Horo/Destruction/ChunkMeshCook.h
    Horo/Destruction/OfflineVoronoi.h
    Horo/Destruction/PreFracturedImport.h
)
horo_configure_target_header_boundary(HoroDestructionCollisionArtifacts PUBLIC_HEADERS
    Horo/Destruction/ChunkCollisionArtifact.h
)

horo_configure_target_header_boundary(HoroDestructionPhysicsCook PUBLIC_HEADERS
    Horo/Destruction/ChunkCollisionCook.h
)

horo_configure_target_header_boundary(HoroDestructionRuntime PUBLIC_HEADERS
    Horo/Destruction/DestructionDamageRuntime.h
    Horo/Destruction/DestructionEventStream.h
)
horo_configure_target_header_boundary(HoroDestructionSaveIntegration PUBLIC_HEADERS
    Horo/Destruction/DestructionRestore.h
    Horo/Destruction/DestructionSaveCapture.h)
horo_configure_target_header_boundary(HoroDestructionSceneIntegration PUBLIC_HEADERS
    Horo/Destruction/DestructionCell.h)
horo_configure_target_header_boundary(HoroDestructionApplication PUBLIC_HEADERS
    Horo/Destruction/DestructionScenePublication.h
    Horo/Destruction/DestructionSceneRestore.h
    Horo/Destruction/DestructionEventDispatcher.h
)
horo_configure_target_header_boundary(HoroDestructionReplication PUBLIC_HEADERS
    Horo/Destruction/DestructionReplication.h
)
horo_configure_target_header_boundary(HoroFractureDocument PUBLIC_HEADERS
    Horo/Editor/FractureAssetDocument.h
)
horo_configure_target_header_boundary(HoroCinematicSequenceAsset PUBLIC_HEADERS
    Horo/Cinematic/CinematicErrors.h
    Horo/Cinematic/CinematicIdentity.h
    Horo/Cinematic/CinematicTime.h
    Horo/Cinematic/CurveSampling.h
    Horo/Cinematic/SequenceAsset.h
    Horo/Cinematic/CompositeClipPlan.h
)
horo_configure_target_header_boundary(HoroCinematicModel PUBLIC_HEADERS
    Horo/Cinematic/EventTrack.h
    Horo/Cinematic/EventTrackErrors.h
    Horo/Cinematic/PropertyTrack.h
    Horo/Cinematic/TransformTrack.h
    Horo/Cinematic/SequenceScene.h
)
horo_configure_target_header_boundary(HoroCinematicRuntime PUBLIC_HEADERS
    Horo/Cinematic/EventDispatcher.h
    Horo/Cinematic/EventSession.h
    Horo/Cinematic/PropertyTrackRuntime.h
    Horo/Cinematic/SequenceEvaluation.h
    Horo/Cinematic/SequenceEvaluationErrors.h
    Horo/Cinematic/SequencePlayer.h
    Horo/Cinematic/SequencePlayerErrors.h
    Horo/Cinematic/SequencePlaybackRuntime.h
    Horo/Cinematic/SequencePlaybackRuntimeErrors.h
)
horo_configure_target_header_boundary(HoroCinematicPackage PUBLIC_HEADERS
    Horo/Cinematic/SequencePackage.h)
horo_configure_target_header_boundary(HoroCinematicMediaBridge PUBLIC_HEADERS
    Horo/Cinematic/SequenceMedia.h)
horo_configure_target_header_boundary(HoroCinematicVfxBridge PUBLIC_HEADERS
    Horo/Cinematic/VfxEventAdapter.h
)
horo_configure_target_header_boundary(HoroCameraRuntime PUBLIC_HEADERS
    # Scene-fenced camera selection, single-view interpolation and host capability admission stay in this boundary.
    Horo/Runtime/Camera/CameraErrors.h
    Horo/Runtime/Camera/CameraService.h
    Horo/Runtime/Camera/CameraViewContext.h
)
horo_configure_target_header_boundary(HoroCinematicCameraRuntime PUBLIC_HEADERS
    Horo/Cinematic/CameraCutRuntime.h
)
horo_configure_target_header_boundary(HoroCinematicScriptBridge PUBLIC_HEADERS
    Horo/Cinematic/GameplayEventAdapter.h
    Horo/Cinematic/ScriptEventCook.h
)
horo_configure_target_header_boundary(HoroNavigationSceneModel NO_PRIVATE_SOURCE_ROOT PUBLIC_HEADERS
    Horo/Navigation/NavigationAgentProfiles.h
    Horo/Navigation/NavigationAreas.h
    Horo/Navigation/NavigationErrors.h
    Horo/Navigation/NavigationIdentity.h
    Horo/Navigation/NavigationLinkTypes.h
    Horo/Navigation/NavigationSourceGeometry.h
)
horo_configure_target_header_boundary(HoroNavigationAuthoringModel PUBLIC_HEADERS
    Horo/Navigation/NavigationBakeTypes.h
    Horo/Navigation/NavigationDataSerialization.h
    Horo/Navigation/NavigationDefinition.h
    Horo/Navigation/NavigationDefinitionSerialization.h
    Horo/Navigation/NavigationSettingsErrors.h
)
horo_configure_target_header_boundary(HoroNavigationApi PUBLIC_HEADERS
    Horo/Navigation/NavMeshData.h
    Horo/Navigation/NavigationBakeSourceValidation.h
    Horo/Navigation/NavigationBakeInput.h
    Horo/Navigation/NavigationBakeScopeId.h
    Horo/Navigation/NavigationBackend.h
    Horo/Navigation/NavigationCapabilities.h
    Horo/Navigation/NavigationLinkValidation.h
    Horo/Navigation/NavigationMeshBuilder.h
    Horo/Navigation/NavigationTileDependencies.h
    Horo/Navigation/NavigationTileArtifact.h
    Horo/Navigation/NavigationOutcomes.h
    Horo/Navigation/NavigationProjectProfiles.h
    Horo/Navigation/NavigationTileDescriptor.h
)
horo_configure_target_header_boundary(HoroNavigationBakeJobs PUBLIC_HEADERS
    Horo/Navigation/NavigationBakeJobs.h
)
horo_configure_target_header_boundary(HoroNavigationRuntime PUBLIC_HEADERS
    Horo/Navigation/NavigationCrowdBatch.h
    Horo/Navigation/NavigationCrowdDiagnostics.h
    Horo/Navigation/NavigationCrowdOverload.h
    Horo/Navigation/NavigationCrowdRelevance.h
    Horo/Navigation/NavigationCrowdSnapshot.h
    Horo/Navigation/NavigationCrowdAvoidance.h
    Horo/Navigation/NavigationDynamicRegistry.h
    Horo/Navigation/NavigationObstacleOverlay.h
    Horo/Navigation/NavigationAgentRegistry.h
    Horo/Navigation/NavigationPathPolicy.h
    Horo/Navigation/NavigationCoordinator.h
    Horo/Navigation/NavigationMovement.h
    Horo/Navigation/NavigationTraversal.h
    Horo/Navigation/NavigationVelocityPipeline.h
    Horo/Navigation/NavigationRuntimeQueues.h
    Horo/Navigation/NavigationRuntimeRebuildJobs.h
    Horo/Navigation/NavigationRuntimeTileRebuild.h
    Horo/Navigation/NavigationWorldLifecycle.h
)
horo_configure_target_header_boundary(HoroProjectAssetRegistrySource PUBLIC_HEADERS
    Horo/Application/ProjectAssetRegistrySource.h
)
horo_configure_target_header_boundary(HoroNavigationBakeSourceModel PUBLIC_HEADERS Horo/Application/NavigationSceneBakeSource.h)
horo_configure_target_header_boundary(HoroNavigationBakeContracts PUBLIC_HEADERS
    Horo/Application/NavigationBakeCommandTypes.h
    Horo/Application/NavigationBakePublication.h
)
horo_configure_target_header_boundary(HoroNavigationBakeAutomation PUBLIC_HEADERS
    Horo/Application/NavigationProjectBakeSource.h
    Horo/Application/NavigationProjectBakeInput.h
    Horo/Application/NavigationBakeApplication.h
    Horo/Application/NavigationPrimitiveGeometry.h
    Horo/Application/NavigationSceneBakeGeometry.h
)
horo_configure_target_header_boundary(HoroNavigationBakeService PUBLIC_HEADERS
    Horo/Application/NavigationBakeService.h
    Horo/Application/NavigationBakeDiagnostics.h
    Horo/Application/NavigationBakeSourceAuthority.h
)
horo_configure_target_header_boundary(HoroNavigationCharacterIntegration PUBLIC_HEADERS
    Horo/Navigation/NavigationCharacterAdapter.h
)
horo_configure_target_header_boundary(HoroNavigationSceneIntegration PUBLIC_HEADERS
    Horo/Navigation/NavigationSceneActivation.h
    Horo/Navigation/NavigationSceneAgentLifecycle.h
    Horo/Navigation/NavigationSceneLinkCapture.h
)
horo_configure_target_header_boundary(HoroNavigationAssetSceneIntegration PUBLIC_HEADERS
    Horo/Navigation/NavMeshAssetLoading.h
    Horo/Navigation/NavigationAssetSceneActivation.h
)
horo_configure_target_header_boundary(HoroNavigationCellContent PUBLIC_HEADERS Horo/Navigation/NavigationCellTileSelection.h)
horo_configure_target_header_boundary(HoroNavigationContentAdmission PUBLIC_HEADERS
    Horo/Application/NavigationContentIntegration.h
)
horo_configure_target_header_boundary(HoroNavigationContentIntegration)
horo_configure_target_header_boundary(HoroXRCoreApi PUBLIC_HEADERS
    Horo/XR/XRCapabilities.h
    Horo/XR/XRContract.h
    Horo/XR/XRErrors.h
    Horo/XR/XRIdentity.h
    Horo/XR/XRHandTracking.h
    Horo/XR/XRInteraction.h
    Horo/XR/XRLightEstimate.h
    Horo/XR/XRLocomotionComfort.h
    Horo/XR/XRPassthrough.h
    Horo/XR/XRPlaneTracking.h
    Horo/XR/XRSpatialHitTest.h
    Horo/XR/XRLoaderPreflight.h
    Horo/XR/XRSpacePose.h
    Horo/XR/XRTrackingSnapshot.h
)
horo_configure_target_header_boundary(HoroXRViewPlan PUBLIC_HEADERS Horo/XR/XRViewRenderPlan.h)
horo_configure_target_header_boundary(HoroXRApi PUBLIC_HEADERS
    Horo/XR/XRLightProjection.h
    Horo/XR/XRMultiviewScene.h
)
horo_configure_target_header_boundary(HoroXRRuntime PUBLIC_HEADERS
    Horo/XR/XRProjectSettings.h
    Horo/XR/XRFakeRuntime.h
    Horo/XR/XRFeatureNegotiation.h
    Horo/XR/XRFrameLifecycle.h
    Horo/XR/XRReprojection.h
    Horo/XR/XRSessionErrors.h
    Horo/XR/XRSessionLifecycle.h
    Horo/XR/XRSpatialAnchors.h
)
horo_configure_target_header_boundary(HoroXRAnchorSaveIntegration PUBLIC_HEADERS
    Horo/XR/XRAnchorPersistence.h
)
horo_configure_target_header_boundary(HoroXRSimulator PUBLIC_HEADERS
    Horo/XR/XRSimulatorScenario.h
    Horo/XR/XRSimulatorRuntime.h
)
horo_configure_target_header_boundary(HoroEditorXRSimulatorModel PUBLIC_HEADERS
    Horo/Editor/XRSimulatorModel.h
)
horo_configure_target_header_boundary(HoroXRInputBindings PUBLIC_HEADERS
    Horo/XR/XRActionBindings.h
    Horo/XR/XRInputProjection.h
)
horo_configure_target_header_boundary(HoroXRCharacterLocomotion PUBLIC_HEADERS
    Horo/XR/XRCharacterLocomotion.h
    Horo/XR/XRLocomotionPolicy.h
)
horo_configure_target_header_boundary(HoroTerrainApi PUBLIC_HEADERS
    Horo/Terrain/FoliageDefinition.h
    Horo/Terrain/TerrainComposition.h
    Horo/Terrain/TerrainDescriptor.h
    Horo/Terrain/TerrainErrors.h
    Horo/Terrain/TerrainFoliageRegistry.h
    Horo/Terrain/TerrainIdentity.h
    Horo/Terrain/TerrainMaterial.h
)
horo_configure_target_header_boundary(HoroTerrainRenderIntegration PUBLIC_HEADERS
Horo/TerrainRenderIntegration/TerrainRenderSnapshot.h
Horo/TerrainRenderIntegration/TerrainTileResourceOwner.h
)

horo_configure_target_header_boundary(HoroTerrainRender PUBLIC_HEADERS
    Horo/TerrainRender/TerrainMaterialBinding.h
)
horo_configure_target_header_boundary(HoroVirtualTextureImport PUBLIC_HEADERS
    Horo/VirtualTexture/SourceImport.h
    Horo/VirtualTexture/TextureReference.h
)
horo_configure_target_header_boundary(HoroVirtualTextureCook PUBLIC_HEADERS
    Horo/VirtualTexture/PageEncoding.h
    Horo/VirtualTexture/PageExtraction.h
)
horo_configure_target_header_boundary(HoroVirtualTextureArtifacts PUBLIC_HEADERS
    Horo/VirtualTexture/PageStore.h
    Horo/VirtualTexture/TextureCookInput.h
)
horo_configure_target_header_boundary(HoroVirtualTexturePublication PUBLIC_HEADERS
    Horo/Application/VirtualTexturePublication.h
)
horo_configure_target_header_boundary(HoroVirtualTextureProvider PUBLIC_HEADERS
    Horo/VirtualTexture/PageProvider.h
    Horo/VirtualTexture/PageProviderSlot.h
)
horo_configure_target_header_boundary(HoroVirtualTextureDemand PUBLIC_HEADERS
    Horo/VirtualTexture/PageDemand.h
    Horo/VirtualTexture/PageHints.h
    Horo/VirtualTexture/PagePriority.h
    Horo/VirtualTexture/PageFeedback.h
    Horo/VirtualTexture/PageReadAdmission.h
    Horo/VirtualTexture/PageReadGroup.h
)
horo_configure_target_header_boundary(HoroTerrainVirtualTexture PUBLIC_HEADERS
    Horo/TerrainVirtualTexture/LayerCookInput.h
)
horo_configure_target_header_boundary(HoroTerrainImport PUBLIC_HEADERS
    Horo/Terrain/FoliageAuthoringSource.h
    Horo/Terrain/TerrainAuthoringSourceCodec.h
    Horo/Terrain/TerrainSourceImport.h
)
horo_configure_target_header_boundary(HoroTerrainAuthoring PUBLIC_HEADERS
    Horo/Editor/TerrainAuthoringDocument.h
)
horo_configure_target_header_boundary(HoroTerrainFoliageCook PUBLIC_HEADERS
    Horo/Terrain/FoliageClusterCook.h
    Horo/Terrain/FoliagePlacementCook.h
)
horo_configure_target_header_boundary(HoroTerrainCook PUBLIC_HEADERS
    Horo/Terrain/TerrainPayloadManifest.h
    Horo/Terrain/TerrainSourceArtifacts.h
    Horo/Terrain/TerrainTileCook.h
)
horo_configure_target_header_boundary(HoroTerrainProducerIntegration PUBLIC_HEADERS
    Horo/Terrain/TerrainProducerSnapshot.h
)
horo_configure_target_header_boundary(HoroTerrainStreaming PUBLIC_HEADERS
    Horo/TerrainStreaming/TerrainResidencyCache.h
)
horo_configure_target_header_boundary(HoroTerrainRuntime PUBLIC_HEADERS
    Horo/Terrain/TerrainAsyncJobs.h
)
horo_configure_target_header_boundary(HoroNavigationNull PUBLIC_HEADERS
    Horo/Navigation/Backends/NullProvider.h
)
horo_configure_target_header_boundary(HoroNavigationRecastDetour PUBLIC_HEADERS
    Horo/Navigation/Backends/RecastDetourProvider.h
)
horo_configure_target_header_boundary(HoroNavigationCrowdDetour PUBLIC_HEADERS
    Horo/Navigation/Backends/RecastDetourCrowdProvider.h
)
horo_configure_target_header_boundary(HoroNavigationCrowdDeterministic PUBLIC_HEADERS
    Horo/Navigation/Backends/DeterministicCrowdProvider.h
)
horo_configure_target_header_boundary_from_manifest(HoroWorldPartitionModel
    "${CMAKE_CURRENT_LIST_DIR}/public-headers/HoroWorldPartitionModel.txt")
horo_configure_target_header_boundary_from_manifest(HoroWorldStreaming
    "${CMAKE_CURRENT_LIST_DIR}/public-headers/HoroWorldStreaming.txt")

horo_configure_target_header_boundary(HoroPrefab PUBLIC_HEADERS
    Horo/Prefab/PrefabMetrics.h
    Horo/Prefab/CookedPrefab.h
    Horo/Prefab/PrefabErrors.h
    Horo/Prefab/PrefabIdentity.h
    Horo/Prefab/PrefabObjectIdentity.h
    Horo/Prefab/PrefabCompositionOrigin.h
    Horo/Prefab/PrefabHardLimits.h
    Horo/Prefab/PrefabLimits.h
    Horo/Prefab/PrefabResolvedObject.h
    Horo/Prefab/PrefabSourceRevision.h
)

horo_configure_target_header_boundary(HoroPrefabRuntime PUBLIC_HEADERS
    Horo/Prefab/PrefabTemplateProvider.h
    Horo/Prefab/PrefabSpawnService.h
    Horo/Prefab/PrefabPersistenceOwner.h
    Horo/Prefab/PrefabCookedOverrides.h
    Horo/Prefab/PreparedPrefabSpawn.h
)

horo_configure_target_header_boundary(HoroPrefabOverrideModel PUBLIC_HEADERS
    Horo/Prefab/PrefabComponentOverrideTypes.h
    Horo/Prefab/PrefabHierarchyOverrideTypes.h
    Horo/Prefab/PrefabValueOverrideTypes.h
)

horo_configure_target_header_boundary(HoroPrefabAuthoring PUBLIC_HEADERS
    Horo/Prefab/PrefabValueOverrides.h
    Horo/Prefab/PrefabValueSnapshot.h
Horo/Prefab/PrefabAssetDependencyClosure.h
Horo/Prefab/PrefabDependencyGraph.h
    Horo/Prefab/PrefabDiagnostics.h
    Horo/Prefab/PrefabDebugSnapshot.h
    Horo/Prefab/PrefabDocument.h
    Horo/Prefab/PrefabHierarchyOverrides.h
    Horo/Prefab/PrefabExpansionCache.h
    Horo/Prefab/PrefabSceneIdentityRemap.h
    Horo/Prefab/PrefabSourceResolver.h
    Horo/Prefab/PrefabTemplateCook.h
)

horo_configure_target_header_boundary(HoroSceneCellSchemas PUBLIC_HEADERS Horo/Runtime/Scene/SceneCellSchemas.h)
horo_configure_target_header_boundary(HoroSceneCellPayload PUBLIC_HEADERS
    Horo/Runtime/Scene/SceneCellPayloadCodec.h
    Horo/Runtime/Scene/SceneCellAttachments.h
    Horo/Runtime/Scene/RuntimeSceneCellPayload.h
    Horo/Runtime/Scene/RuntimeSceneCellLayers.h
    Horo/Runtime/Scene/IncrementalSceneCellCook.h
    Horo/Runtime/Scene/WorldBuildValidation.h
)

horo_configure_target_header_boundary(HoroPrefabSceneExpansion PUBLIC_HEADERS
    Horo/Prefab/PrefabSceneExpansion.h
)
horo_configure_target_header_boundary(HoroPrefabCookHost PUBLIC_HEADERS
    Horo/Application/PrefabSceneCookHost.h
)

horo_configure_target_header_boundary(HoroMeshData PUBLIC_HEADERS Horo/Runtime/Render/MeshData.h)
horo_configure_target_header_boundary(HoroRenderResourceIdentity PUBLIC_HEADERS Horo/Runtime/Render/RenderResourceIdentity.h)
horo_configure_target_header_boundary(HoroRenderSurface NO_PRIVATE_SOURCE_ROOT PUBLIC_HEADERS
    Horo/Runtime/Render/RenderAdapter.h
    Horo/Runtime/Render/RenderAdapterErrors.h
    Horo/Runtime/Render/RenderDisplay.h
    Horo/Runtime/Render/RenderDisplayErrors.h
    Horo/Runtime/Render/RenderPresentationOutput.h
    Horo/Runtime/Render/FramePacing.h
    Horo/Runtime/Render/FramePacingErrors.h
    Horo/Runtime/Render/PresentMode.h
    Horo/Runtime/Render/PresentModeErrors.h
    Horo/Runtime/Render/RenderSurfaceLifecycle.h
    Horo/Runtime/Render/RenderSurfaceLifecycleErrors.h
    Horo/Runtime/Render/RenderResource.h
    Horo/Runtime/Render/RenderResourceDescriptorErrors.h
    Horo/Runtime/Render/RenderResourceDescriptors.h
)
horo_configure_target_header_boundary(HoroRenderLightTypes PUBLIC_HEADERS Horo/Runtime/Render/RenderLight.h)
horo_configure_target_header_boundary(HoroRenderSceneData NO_PRIVATE_SOURCE_ROOT PUBLIC_HEADERS
    Horo/Runtime/Render/Mesh.h
    Horo/Runtime/Render/RenderScene.h
    Horo/Runtime/Render/LightCulling.h
    Horo/Runtime/Render/SceneColorEncoding.h
    Horo/Runtime/Render/DirectionalShadow.h
    Horo/Runtime/Render/DirectionalShadowErrors.h
    Horo/Runtime/Render/MotionHistory.h
    Horo/Runtime/Render/MotionHistoryErrors.h
    Horo/Runtime/Render/TemporalHistory.h
    Horo/Runtime/Render/TemporalHistoryErrors.h
)
horo_configure_target_header_boundary(HoroShaderContracts NO_PRIVATE_SOURCE_ROOT PUBLIC_HEADERS
    Horo/Runtime/Render/ShaderArtifact.h
    Horo/Runtime/Render/ShaderCompilerPipeline.h
    Horo/Runtime/Render/ShaderCompilerPipelineErrors.h
    Horo/Runtime/Render/ShaderHotReloadTarget.h
    Horo/Runtime/Render/ShaderManifest.h
    Horo/Runtime/Render/ShaderManifestErrors.h
    Horo/Runtime/Render/ShaderReflection.h
    Horo/Runtime/Render/ShaderReflectionErrors.h
)
horo_configure_target_header_boundary(HoroRenderGraphData NO_PRIVATE_SOURCE_ROOT PUBLIC_HEADERS
    Horo/Runtime/Render/RenderGraph.h
    Horo/Runtime/Render/RenderGraphExecution.h
    Horo/Runtime/Render/RenderGraphExecutionErrors.h
    Horo/Runtime/Render/RenderGraphErrors.h
    Horo/Runtime/Render/RenderGraphSynchronization.h
    Horo/Runtime/Render/RenderGraphSynchronizationErrors.h
    Horo/Runtime/Render/RenderGraphLifetime.h
    Horo/Runtime/Render/RenderGraphLifetimeErrors.h
    Horo/Runtime/Render/RenderSubmission.h
)
horo_configure_target_header_boundary(HoroRenderMaterialData PUBLIC_HEADERS
    Horo/Runtime/Render/RenderMaterialRasterTypes.h
    Horo/Runtime/Render/StandardPbrMaterial.h
    Horo/Runtime/Render/StandardPbrMaterialErrors.h
)
horo_configure_target_header_boundary(HoroVfxRenderData PUBLIC_HEADERS
    Horo/Runtime/Render/VfxGpuSimulation.h
    Horo/Runtime/Render/VfxGpuKernel.h
)
horo_configure_target_header_boundary(HoroRenderApi PUBLIC_HEADERS
    Horo/Runtime/Render/MultiviewMotionHistory.h
    Horo/Runtime/Render/MultiviewSceneExtraction.h
    Horo/Runtime/Render/MultiviewGraphWorkload.h
    Horo/Runtime/Render/MultiviewShaderParameters.h
    Horo/Runtime/Render/MultiviewExtractionErrors.h
Horo/Runtime/Render/VfxDrawData.h
    Horo/Runtime/Render/VfxShaderParameters.h
    Horo/Runtime/Render/VfxFrameUpload.h
Horo/Runtime/Render/VfxGraphWorkload.h
Horo/Runtime/Render/VfxGraphScheduling.h
    Horo/Runtime/Render/ClusteredLightGrid.h
    Horo/Runtime/Render/LightCullingKernel.h
    Horo/Runtime/Render/LightFrameLayout.h
    Horo/Runtime/Render/LightFrameUpload.h
    Horo/Runtime/Render/PostProcessSettings.h
    Horo/Runtime/Render/ColorPipeline.h
    Horo/Runtime/Render/ColorOutputProgram.h
    Horo/Runtime/Render/Exposure.h
    Horo/Runtime/Render/ExposureGpuKernel.h
    Horo/Runtime/Render/ExposureGpuWorkload.h
    Horo/Runtime/Render/PostProcessVolumes.h
    Horo/Runtime/Render/PostProcessGraph.h
    Horo/Runtime/Render/ReconstructionFrame.h
    Horo/Runtime/Render/NativeReconstructionKernel.h
    Horo/Runtime/Render/PostProcessErrors.h
    Horo/Runtime/Render/MaterialBindingBackend.h
    Horo/Runtime/Render/MaterialBinding.h
    Horo/Runtime/Render/MaterialBindingIdentity.h
    Horo/Runtime/Render/MaterialBindingErrors.h
    Horo/Runtime/Render/PipelinePreparation.h
    Horo/Runtime/Render/PipelinePreparationErrors.h
    Horo/Runtime/Render/PipelineCache.h
    Horo/Runtime/Render/PipelineCacheErrors.h
    Horo/Runtime/Render/RenderBackend.h
    Horo/Runtime/Render/RenderParallelWork.h
    Horo/Runtime/Render/RenderCapabilities.h
    Horo/Runtime/Render/DynamicResolution.h
    Horo/Runtime/Render/RenderGraphWorkload.h
    Horo/Runtime/Render/UiPaintWorkload.h
    Horo/Runtime/Render/UiPaintKernel.h
    Horo/Runtime/Render/UiPaintFrameUpload.h
    Horo/Runtime/Render/RenderMemoryTypes.h
    Horo/Runtime/Render/RenderShaderResources.h
    Horo/Runtime/Render/RenderShaderResourceErrors.h
    Horo/Runtime/Render/ShaderPermutation.h
    Horo/Runtime/Render/ShaderPermutationErrors.h
    Horo/Runtime/Render/StandardPbrPassPlan.h
    Horo/Runtime/Render/StandardPbrPassPlanErrors.h
    Horo/Runtime/Render/Texture.h
)
horo_configure_target_header_boundary(HoroSceneRenderExtraction PUBLIC_HEADERS
    Horo/Runtime/Render/LightSceneExtraction.h
)
horo_configure_target_header_boundary(HoroWorldRenderOrigin PUBLIC_HEADERS
    Horo/Runtime/Render/RenderOriginScene.h
)
horo_configure_target_header_boundary(HoroRenderBackendRegistry PUBLIC_HEADERS
    Horo/Runtime/Render/RenderBackendRegistry.h
)
horo_configure_target_header_boundary(HoroShaderCompilation)
horo_configure_target_header_boundary(HoroRenderGraphInspection PUBLIC_HEADERS
    Horo/Runtime/Render/RenderGraphInspection.h
    Horo/Runtime/Render/RenderGraphInspectionErrors.h
)
horo_configure_target_header_boundary(HoroRenderFrontend PUBLIC_HEADERS
    Horo/Runtime/Render/NativeReconstructionViewHistory.h
    Horo/Runtime/Render/ImageProviderRegistry.h
    Horo/Runtime/Render/LightFrameBufferPool.h
    Horo/Runtime/Render/UiPaintFrameBufferPool.h
    Horo/Runtime/Render/UiPaintProgram.h
    Horo/Runtime/Render/RenderFrontend.h
    Horo/Runtime/Render/VfxGpuGraphScheduling.h
    Horo/Runtime/Render/RenderGraphTransientResources.h
    Horo/Runtime/Render/RenderMemoryBudget.h
    Horo/Runtime/Render/RenderMemoryBudgetErrors.h
    Horo/Runtime/Render/RenderReadback.h
    Horo/Runtime/Render/RenderReadbackErrors.h
    Horo/Runtime/Render/RenderTransferLimits.h
    Horo/Runtime/Render/RenderUpload.h
    Horo/Runtime/Render/RenderUploadErrors.h
    Horo/Runtime/Render/RenderQuery.h
    Horo/Runtime/Render/RenderQueryErrors.h
    Horo/Runtime/Render/UiRenderComposition.h
    Horo/Runtime/Render/UiRenderSubmission.h
)
horo_configure_target_header_boundary(HoroPrimitiveMesh PUBLIC_HEADERS Horo/Runtime/Scene/PrimitiveMesh.h)
horo_configure_target_header_boundary(HoroSceneModel PUBLIC_HEADERS
    Horo/Runtime/Scene/PropertyBindingErrors.h
    Horo/Runtime/Scene/PropertyBindingRegistry.h
)
horo_configure_target_header_boundary(HoroRenderNull PUBLIC_HEADERS
    Horo/Runtime/Render/NullBackendModule.h
)
horo_configure_target_header_boundary(HoroRenderOpenGL)
horo_configure_target_header_boundary(HoroRenderMetal)
horo_configure_target_header_boundary(HoroRenderVulkan)
horo_configure_target_header_boundary(HoroRenderD3D12)

horo_configure_target_header_boundary(HoroEditorDataBus PUBLIC_HEADERS
    Horo/Editor/EditorDataBus.h
    Horo/Editor/EditorSurfaceEventContext.h
)
horo_configure_target_header_boundary(HoroEditorNavigationDocument PUBLIC_HEADERS
    Horo/Editor/NavigationDefinitionDocument.h
    Horo/Editor/NavigationDefinitionSnapshot.h
)
horo_configure_target_header_boundary(HoroEditorSceneTransactionContracts NO_PRIVATE_SOURCE_ROOT PUBLIC_HEADERS
    Horo/Editor/SceneTransactionContext.h
    Horo/Editor/SceneTransactionPolicy.h
)
horo_configure_target_header_boundary(HoroEditorSceneEditPreparation PUBLIC_HEADERS
    Horo/Editor/InspectorBehaviorBinding.h
    Horo/Editor/InspectorBehaviorTarget.h
    Horo/Editor/SceneTransactionTypes.h
)
horo_configure_target_header_boundary(HoroEditorColliderPresentation NO_PRIVATE_SOURCE_ROOT PUBLIC_HEADERS
    Horo/Editor/ColliderEditTypes.h
    Horo/Editor/ColliderPresentation.h
)
horo_configure_target_header_boundary(HoroEditorPhysicsEditPreparation PUBLIC_HEADERS
    Horo/Editor/PhysicsInspector.h
    Horo/Editor/PhysicsInspectorTypes.h
)
horo_configure_target_header_boundary(HoroEditorNavigationEditPreparation PUBLIC_HEADERS
    Horo/Editor/NavigationInspector.h
    Horo/Editor/NavigationInspectorEdit.h
)
horo_configure_target_header_boundary(HoroEditorSceneDocument PUBLIC_HEADERS Horo/Editor/SceneDocumentTransaction.h)
horo_configure_target_header_boundary(HoroEditorSceneDocumentValidationInternal)
horo_configure_target_header_boundary(HoroEditorScenePersistence)
horo_configure_target_header_boundary(HoroEditorDocumentRecovery PUBLIC_HEADERS Horo/Editor/DocumentRecoveryService.h)
horo_configure_target_header_boundary(HoroEditorDocumentRecoveryRecord PUBLIC_HEADERS Horo/Editor/DocumentRecoveryRecord.h)
horo_configure_target_header_boundary_from_manifest(HoroEditorWorldDocumentTypes
    "${CMAKE_CURRENT_LIST_DIR}/public-headers/HoroEditorWorldDocumentTypes.txt")
horo_configure_target_header_boundary(HoroEditorWorldBrowserInternal)
horo_configure_target_header_boundary_from_manifest(HoroEditorWorldSourceGeometry
    "${CMAKE_CURRENT_LIST_DIR}/public-headers/HoroEditorWorldSourceGeometry.txt")
horo_configure_target_header_boundary_from_manifest(HoroEditorWorldWorkspace
    "${CMAKE_CURRENT_LIST_DIR}/public-headers/HoroEditorWorldWorkspace.txt")
horo_configure_target_header_boundary_from_manifest(HoroEditorWorldStreamingPreview
    "${CMAKE_CURRENT_LIST_DIR}/public-headers/HoroEditorWorldStreamingPreview.txt")
horo_configure_target_header_boundary(HoroEditorModel)
horo_configure_target_header_boundary(HoroEditorPrefabHierarchy)
horo_configure_target_header_boundary(HoroEditorPrefabSourceCapture)
horo_configure_target_header_boundary(HoroEditorNavigationSettingsWorkflow PUBLIC_HEADERS
    Horo/Editor/NavigationSettingsWorkflow.h
)
horo_configure_target_header_boundary(HoroEditorViewportProjectionInternal)
horo_configure_target_header_boundary(HoroEditorGameViewportPresentationInternal)
horo_configure_target_header_boundary(HoroEditorGameInspectionInternal)
horo_configure_target_header_boundary(HoroEditorGamePanelPresentationInternal)
horo_configure_target_header_boundary(HoroEditorInspectorContributionProjectionInternal)
horo_configure_target_header_boundary(HoroEditorInspectorContributionViewInternal)
horo_configure_target_header_boundary(HoroEditorExtensionFormResourcesInternal)
horo_configure_target_header_boundary(HoroEditorViewportCameraInternal)
horo_configure_target_header_boundary(HoroEditorViewportLightMarkersInternal)
horo_configure_target_header_boundary(HoroEditorTransformGizmoMathInternal)
horo_configure_target_header_boundary(HoroEditorInspectorRegistryInternal)
horo_configure_target_header_boundary(HoroEditorInspectorComponentEditTypesInternal)
horo_configure_target_header_boundary(HoroEditorInspectorEditSessionInternal)
horo_configure_target_header_boundary(HoroEditorInspectorComponentViewInternal)
horo_configure_target_header_boundary(HoroEditorInspectorFieldsInternal)
horo_configure_target_header_boundary(HoroEditorInspectorPhysicsFieldsInternal)
horo_configure_target_header_boundary(HoroEditorPhysicsInspectorPresentationInternal)
horo_configure_target_header_boundary(HoroEditorNavigationInspectorSessionInternal)
horo_configure_target_header_boundary(HoroEditorNavigationInspectorPresentationInternal)
horo_configure_target_header_boundary(HoroEditorTransformGizmoGeometryInternal)
horo_configure_target_header_boundary(HoroEditorTransformGizmoControllerInternal)
horo_configure_target_header_boundary(HoroEditorViewportCaptureInternal)
horo_configure_target_header_boundary(HoroEditorViewportInteractionInternal NO_PRIVATE_SOURCE_ROOT)
horo_configure_target_header_boundary(HoroEditorViewportPresentationInternal NO_PRIVATE_SOURCE_ROOT)
horo_configure_target_header_boundary(HoroEditorViewportNavigationInternal)
horo_configure_target_header_boundary(HoroEditorViewportPickingInternal)
horo_configure_target_header_boundary(HoroEditorAssetDropPolicyInternal)
horo_configure_target_header_boundary(HoroEditorViewportSnapshotInternal)
horo_configure_target_header_boundary(HoroEditorWorkspaceViewportPublicationInternal)
horo_configure_target_header_boundary(HoroEditorAssetViewportPlacementInternal)
horo_configure_target_header_boundary(HoroEditorPrefabDropGeometryInternal)
horo_configure_target_header_boundary(HoroEditorViewportScene)
horo_configure_target_header_boundary(HoroEditorSceneRuntimeConversion)
horo_configure_target_header_boundary(HoroEditorRenderExtraction)
horo_configure_target_header_boundary(HoroEditorXrSceneInternal)
horo_configure_target_header_boundary(HoroModelProvider PUBLIC_HEADERS
    Horo/Agent/ModelProvider.h
)
horo_configure_target_header_boundary(HoroModelProviderAdapters PUBLIC_HEADERS
    Horo/Agent/ReferenceModelProviders.h
)

horo_configure_target_header_boundary(HoroWorkspaceCommandContracts PUBLIC_HEADERS
    Horo/Editor/ActivityBarSlot.h
    Horo/Editor/AgentSceneSelectionSnapshot.h
    Horo/Editor/EditorSurfaceIdentity.h
    Horo/Editor/WorkspaceDockArea.h
    Horo/Editor/WorkspaceDocumentErrors.h
    Horo/Editor/WorkspaceDocumentTab.h
    Horo/Editor/WorkspaceMcpControls.h
)

horo_configure_target_header_boundary(HoroEditorLocalization PUBLIC_HEADERS
    Horo/Editor/Localization/ILocalizationService.h
    Horo/Editor/Localization/LocalizationService.h
    Horo/Editor/Localization/LocalizationTypes.h
    Horo/Editor/Localization/LocalizedGui.h
)
horo_configure_target_header_boundary(HoroEditorGuiLiveApi PUBLIC_HEADERS
    Horo/Editor/GuiLiveReload.h
)
horo_configure_target_header_boundary(HoroEditorGuiContext PUBLIC_HEADERS
    Horo/Editor/GuiContentRegion.h
    Horo/Editor/EditorGuiContext.h
)
horo_configure_target_header_boundary(HoroEditorMicrophoneControls PUBLIC_HEADERS
    Horo/Editor/EditorMicrophoneControls.h
    Horo/Editor/EditorMicrophoneMonitorSettings.h
)
horo_configure_target_header_boundary(HoroEditorPresentationContracts PUBLIC_HEADERS
    Horo/Editor/AgentEditorDiagnosticsSnapshot.h
    Horo/Editor/WorkspacePanelContext.h
)
horo_configure_target_header_boundary(HoroEditorWorkspacePanelContract PUBLIC_HEADERS
    Horo/Editor/IWorkspacePanel.h
)
horo_configure_target_header_boundary(HoroEditorMenuModel PUBLIC_HEADERS Horo/Editor/EditorMenuModel.h)
horo_configure_target_header_boundary(HoroEditorStatusBarModel PUBLIC_HEADERS Horo/Editor/EditorStatusBarModel.h)
horo_configure_target_header_boundary(HoroEditorStatusBarInternal)
horo_configure_target_header_boundary(HoroEditorNotifications PUBLIC_HEADERS Horo/Editor/NotificationService.h)
horo_configure_target_header_boundary(HoroEditorSnackbar PUBLIC_HEADERS Horo/Editor/EditorSnackbarHost.h)
horo_configure_target_header_boundary(HoroEditorHierarchyModel PUBLIC_HEADERS Horo/Editor/HierarchyModel.h)
horo_configure_target_header_boundary(HoroEditorHierarchyProjectionInternal)
horo_configure_target_header_boundary(HoroEditorHierarchyPresentationInternal)
horo_configure_target_header_boundary(HoroUiCanvasSourceHostInternal PUBLIC_HEADERS Horo/Editor/UiCanvasSource.h)
horo_configure_target_header_boundary(HoroEditorUiCanvasDocument PUBLIC_HEADERS Horo/Editor/UiCanvasDocument.h)
horo_configure_target_header_boundary(HoroEditorUiCanvasEditTypes PUBLIC_HEADERS Horo/Editor/UiCanvasEditTypes.h)
horo_configure_target_header_boundary(HoroEditorUiInspectorResources PUBLIC_HEADERS Horo/Editor/UiInspectorResources.h)
horo_configure_target_header_boundary(HoroUiInspectorInternal)
horo_configure_target_header_boundary(HoroEditorNumberParsingInternal)
horo_configure_target_header_boundary(HoroEditorUiCanvasPresentationModelInternal)
horo_configure_target_header_boundary(HoroEditorUiCanvasPresentationInternal)
horo_configure_target_header_boundary(HoroEditorSourceSnapshots PUBLIC_HEADERS
    Horo/Editor/SourceDocumentErrors.h
    Horo/Editor/SourceDocumentLimits.h
    Horo/Editor/SourceDocumentPublicationFence.h
    Horo/Editor/SourceDocumentSnapshot.h
    Horo/Editor/SourceDocumentTypes.h
    Horo/Editor/SourceEditBatch.h
    Horo/Editor/SourceEditingTypes.h
    Horo/Editor/SourceFileOpenRequest.h
    Horo/Editor/SourceLanguageRequest.h
    Horo/Editor/SourceLanguageRequestKind.h
    Horo/Editor/SourceSaveRequest.h
    Horo/Editor/SourceSaveResult.h
)
horo_configure_target_header_boundary(HoroEditorSourceInteraction PUBLIC_HEADERS
    Horo/Editor/SourceEditingCommand.h
    Horo/Editor/SourceEditingPlan.h
    Horo/Editor/SourceEditingPublication.h
)
horo_configure_target_header_boundary(HoroEditorSourceDocuments PUBLIC_HEADERS
    Horo/Editor/SourceFileOpenService.h
    Horo/Editor/SourceDocumentService.h
    Horo/Editor/SourceEditingCommands.h
    Horo/Editor/SourceLanguageSession.h
    Horo/Editor/SequenceDocument.h
)
horo_configure_target_header_boundary(HoroEditorChangeProposals PUBLIC_HEADERS Horo/Editor/ProposedChangeSet.h)
horo_configure_target_header_boundary(HoroEditorCollisionSettings PUBLIC_HEADERS
    Horo/Editor/ProjectCollisionSettingsStore.h
    Horo/Editor/CollisionProjectSettingsSession.h
)
horo_configure_target_header_boundary(HoroEditorNativeAssetRegistrySource PUBLIC_HEADERS Horo/Editor/NativeAssetRegistrySource.h)
horo_configure_target_header_boundary(HoroEditorSemanticHistory PUBLIC_HEADERS
    Horo/Editor/SemanticDocumentHistory.h
)
horo_configure_target_header_boundary(HoroEditorAnimationDocument PUBLIC_HEADERS
    Horo/Editor/AnimationGraphDocument.h
)
horo_configure_target_header_boundary(HoroEditorBlackboardDocument PUBLIC_HEADERS
    Horo/Editor/BlackboardSchemaDocument.h
)
horo_configure_target_header_boundary(HoroEditorBlackboardSnapshotTypes PUBLIC_HEADERS
    Horo/Editor/BlackboardReferenceEdit.h
    Horo/Editor/BlackboardSchemaEdit.h
    Horo/Editor/BlackboardSchemaSnapshot.h
)
horo_configure_target_header_boundary(HoroEditorPCGDocument PUBLIC_HEADERS
    Horo/Editor/PCGDocumentSessionId.h
    Horo/Editor/PCGDocumentTypes.h
    Horo/Editor/PCGGraphDocument.h
    Horo/Editor/PCGPreviewSnapshot.h
)
horo_configure_target_header_boundary(HoroEditorPCGDocumentSessions PUBLIC_HEADERS
    Horo/Editor/PCGGraphDocumentService.h
    Horo/Editor/PCGPreviewOverlay.h
    Horo/Editor/PCGPreviewSession.h
)
horo_configure_target_header_boundary(HoroEditorPCGWorkspaceModelInternal)
horo_configure_target_header_boundary(HoroEditorAudioAuthoring PUBLIC_HEADERS
    Horo/Editor/AdaptiveMusicDocument.h
    Horo/Editor/AudioClipDocument.h
    Horo/Editor/MixerPanelSession.h
    Horo/Editor/SoundGeneratorDocument.h
)
horo_configure_target_header_boundary(HoroEditorAudioPreview PUBLIC_HEADERS
    Horo/Editor/AudioEditorDocument.h
    Horo/Editor/AudioComponentPreview.h
    Horo/Editor/AudioComponentPreviewOutputSwitch.h
    Horo/Editor/AudioComponentPreviewState.h
)
horo_configure_target_header_boundary(HoroEditorMixerDocument PUBLIC_HEADERS
    Horo/Editor/MixerAssetDocument.h
)
horo_configure_target_header_boundary(HoroEditorSettingsStore PUBLIC_HEADERS
    Horo/Editor/EditorSettingsStore.h
)
horo_configure_target_header_boundary(HoroEditorSettings PUBLIC_HEADERS
    Horo/Editor/EditorConfiguration.h
    Horo/Editor/EditorSettingsEvents.h
    Horo/Editor/EditorSettingsService.h
)
horo_configure_target_header_boundary(HoroEditorInputActionsInternal)
horo_configure_target_header_boundary(HoroEditorInputMappingPresentationInternal)
horo_configure_target_header_boundary(HoroEditorServiceErrorsInternal)
horo_configure_target_header_boundary(HoroEditorProjectMetadataInternal)
horo_configure_target_header_boundary(HoroEditorProjectIntegrity PUBLIC_HEADERS
    Horo/Editor/ProjectIntegrityValidatorService.h
)
horo_configure_target_header_boundary(HoroEditorProjectSessionIdentity PUBLIC_HEADERS Horo/Editor/ProjectSessionIdentity.h)
horo_configure_target_header_boundary(HoroEditorRouteContracts PUBLIC_HEADERS Horo/Editor/GuiRoute.h)
horo_configure_target_header_boundary(HoroEditorRecentProjects PUBLIC_HEADERS Horo/Editor/RecentProject.h)
horo_configure_target_header_boundary(HoroEditorStartupViewModel PUBLIC_HEADERS
    Horo/Editor/RecentProjectTypes.h
    Horo/Editor/WelcomeViewModel.h
)
horo_configure_target_header_boundary(HoroEditorWelcome PUBLIC_HEADERS Horo/Editor/WelcomeController.h)
horo_configure_target_header_boundary(HoroEditorProjectOpen PUBLIC_HEADERS
    Horo/Editor/ProjectOpenService.h
    Horo/Editor/ProjectSession.h
    Horo/Editor/RecentProjectInspectionService.h
)
horo_configure_target_header_boundary(HoroEditorProjectCreationController PUBLIC_HEADERS
    Horo/Editor/ProjectCreationController.h)
horo_configure_target_header_boundary(HoroEditorProjectCreation PUBLIC_HEADERS
    Horo/Editor/ProjectCreationService.h
)
horo_configure_target_header_boundary(HoroEditorModalHost PUBLIC_HEADERS Horo/Editor/EditorModalHost.h)
horo_configure_target_header_boundary(HoroEditorNavigationProjectSettings PUBLIC_HEADERS
    Horo/Editor/NavigationProjectSettingsSession.h)
horo_configure_target_header_boundary(HoroEditorPrefabProjectSettings PUBLIC_HEADERS
    Horo/Editor/PrefabProjectSettingsSession.h)
horo_configure_target_header_boundary(HoroEditorBuildReleaseModalSessionInternal)
horo_configure_target_header_boundary(HoroEditorBuildReleasePresentationInternal)
horo_configure_target_header_boundary(HoroEditorWorldLayerPresentationInternal)
horo_configure_target_header_boundary(HoroEditorWorldSourceViewportInternal)
horo_configure_target_header_boundary(HoroEditorWorldCompositionPresentationInternal)
horo_configure_target_header_boundary(HoroEditorSettingsPresentationInternal PUBLIC_HEADERS
    Horo/Editor/SettingsModal.h
    Horo/Editor/SettingsModalDraft.h
)
horo_configure_target_header_boundary(HoroEditorPlayTopologyModalInternal)
horo_configure_target_header_boundary(HoroEditorSourceDocumentCloseModalInternal)
horo_configure_target_header_boundary(HoroEditorGameplayBehaviorAuthoringInternal)
horo_configure_target_header_boundary(HoroEditorNavigationViewportAccess PUBLIC_HEADERS
    Horo/Editor/NavigationViewportAccess.h)
horo_configure_target_header_boundary(HoroEditorNavigationViewport PUBLIC_HEADERS
    Horo/Editor/NavigationOverlayFilter.h
    Horo/Editor/NavigationViewportGeometry.h
    Horo/Editor/NavigationViewportSnapshot.h)
horo_configure_target_header_boundary(HoroEditorNavigationBakeWorkspace NO_PRIVATE_SOURCE_ROOT
    PUBLIC_HEADERS Horo/Editor/NavigationBakeWorkspace.h)
horo_configure_target_header_boundary(HoroEditorCinematicPropertyBindings
    PUBLIC_HEADERS Horo/Editor/CinematicPropertyBindings.h)
horo_configure_target_header_boundary(HoroEditorEngineEventBridge
    PUBLIC_HEADERS Horo/Editor/EditorEngineEventBridge.h)
horo_configure_target_header_boundary(HoroEditorServiceRegistry PUBLIC_HEADERS Horo/Editor/EditorServiceRegistry.h)
horo_configure_target_header_boundary(HoroEditorServices)
horo_configure_target_header_boundary(HoroEditorDecisionGraphModelInternal)
horo_configure_target_header_boundary(HoroEditorDecisionGraphHistoryInternal)
horo_configure_target_header_boundary(HoroEditorDecisionCanvasInternal)
horo_configure_target_header_boundary(HoroEditorDecisionAuthoringViewInternal)
horo_configure_target_header_boundary(HoroEditorBlackboardPresentationInternal)
horo_configure_target_header_boundary(HoroEditorBlackboardUsageReviewInternal NO_PRIVATE_SOURCE_ROOT)
horo_configure_target_header_boundary(HoroEditorEnvironmentQueryAuthoringInternal)
horo_configure_target_header_boundary(HoroEditorEnvironmentQuerySourceInternal)
horo_configure_target_header_boundary(HoroEditorDecisionLayoutStorageInternal)
horo_configure_target_header_boundary(HoroEditorDecisionSaveJournalInternal)
horo_configure_target_header_boundary(HoroEditorDecisionSubtreeInternal)
horo_configure_target_header_boundary(HoroEditorSourceLexingInternal)
horo_configure_target_header_boundary(HoroEditorSourcePresentationInternal)
horo_configure_target_header_boundary(HoroEditorSourceReviewInternal)
horo_configure_target_header_boundary(HoroEditorSourceWidgetInternal)
horo_configure_target_header_boundary(HoroEditorSourceDocumentViewInternal)
horo_configure_target_header_boundary(HoroEditorSourceNavigationInternal)
horo_configure_target_header_boundary(HoroEditorSourceWorkspaceProjectionInternal)
horo_configure_target_header_boundary(HoroEditorTerrainBrushesInternal)
horo_configure_target_header_boundary(HoroEditorTerrainViewportGeometryInternal)
horo_configure_target_header_boundary(HoroEditorTerrainViewportToolInternal)
horo_configure_target_header_boundary(HoroEditorTerrainAssetFormatInternal)
horo_configure_target_header_boundary(HoroEditorTerrainDocumentHostInternal)
horo_configure_target_header_boundary(HoroEditorFoliagePalettePresentationInternal)
horo_configure_target_header_boundary(HoroEditorTerrainAssetCreationModalInternal)
horo_configure_target_header_boundary(HoroPrefabDocumentSessionInternal)
horo_configure_target_header_boundary(HoroEditorPrefabCreationInternal)
horo_configure_target_header_boundary(HoroEditorPrefabCreationModalInternal)
horo_configure_target_header_boundary(HoroEditorPrefabAssetPreviewInternal)
horo_configure_target_header_boundary(HoroEditorPrefabApplyInternal)
horo_configure_target_header_boundary(HoroEditorContentBrowserModelInternal)
horo_configure_target_header_boundary(HoroEditorPlaySceneCompositionInternal)
horo_configure_target_header_boundary(HoroEditorPlaySaveBindingInternal)
horo_configure_target_header_boundary(HoroEditorPlaySceneHostInternal)
horo_configure_target_header_boundary(HoroEditorSaveLoadManagerModalInternal)
horo_configure_target_header_boundary(HoroEditorSceneConflictCompareModalInternal)
horo_configure_target_header_boundary(HoroEditorSceneComparisonValuesInternal)
horo_configure_target_header_boundary(HoroEditorProjectGameplayRegistryInternal)
horo_configure_target_header_boundary(HoroEditorPlaySaveRetirementInternal)
horo_configure_target_header_boundary(HoroEditorPlaySessionInternal)
horo_configure_target_header_boundary(HoroEditorWorkspaceDockRoutingInternal NO_PRIVATE_SOURCE_ROOT)
horo_configure_target_header_boundary(HoroEditorWorkspaceLayoutModel PUBLIC_HEADERS
    Horo/Editor/EditorWorkspaceEvents.h
    Horo/Editor/ActivityBarLayout.h
    Horo/Editor/WorkspaceLayout.h
    Horo/Editor/WorkspacePanelDropKind.h
    Horo/Editor/WorkspacePanelId.h
    Horo/Editor/WorkspacePanelPresentation.h
)
horo_configure_target_header_boundary(HoroEditorWorkspaceLayout PUBLIC_HEADERS
    Horo/Editor/WorkspaceLayoutPersistence.h
    Horo/Editor/WorkspacePanelHost.h
)
horo_configure_target_header_boundary(HoroEditorWorkspacePanelRegistry PUBLIC_HEADERS
    Horo/Editor/WorkspacePanelRegistry.h
)

horo_configure_target_header_boundary(HoroEditorViewportOpenGL)
horo_configure_target_header_boundary(HoroEditorPresentationSurfaceInternal NO_PRIVATE_SOURCE_ROOT)
horo_configure_target_header_boundary(HoroSdlOpenGLPresentationInternal)
horo_configure_target_header_boundary(HoroEditorViewportMetal)
horo_configure_target_header_boundary(HoroInputSdl)
horo_configure_target_header_boundary(HoroRuntimeUiInput PUBLIC_HEADERS
    Horo/Runtime/Ui/UiNavigationInput.h
    Horo/Runtime/Ui/UiInputDebugger.h
    Horo/Runtime/Ui/UiPointerInput.h
)
horo_configure_target_header_boundary(HoroEditorTheme PUBLIC_HEADERS
    Horo/Editor/DesignSystem/DesignTokens.h
    Horo/Editor/EditorTheme.h
)
horo_configure_target_header_boundary(HoroEditorUiLayout PUBLIC_HEADERS
    Horo/Editor/EditorUiLayout.h
    Horo/Editor/EditorUiModal.h
    Horo/Editor/EditorUiModalSplitPane.h
    Horo/Editor/EditorUiStack.h
    Horo/Editor/EditorUiModalStack.h
)
horo_configure_target_header_boundary(HoroEditorUiDockLayout PUBLIC_HEADERS Horo/Editor/EditorUiDockLayout.h)
horo_configure_target_header_boundary(HoroEditorIcons PUBLIC_HEADERS
    Horo/Editor/EditorIcons.h
)
horo_configure_target_header_boundary(HoroEditorUiTable PUBLIC_HEADERS Horo/Editor/EditorUiTable.h)
horo_configure_target_header_boundary(HoroEditorDesignSystem PUBLIC_HEADERS
    Horo/Editor/EditorUiComponents.h
)
horo_configure_target_header_boundary(HoroEditorFormRowsInternal)
horo_configure_target_header_boundary(HoroEditorThemeLiveReloadInternal)
horo_configure_target_header_boundary(HoroEditorSequenceDocumentViewInternal)
horo_configure_target_header_boundary(HoroEditorSequenceTimelineModel PUBLIC_HEADERS
    Horo/Editor/SequenceTimelineModel.h
    Horo/Editor/SequenceTimelineState.h
)
horo_configure_target_header_boundary(HoroEditorSequenceTimeline PUBLIC_HEADERS
    Horo/Editor/SequenceTimelineControl.h
)
horo_configure_target_header_boundary(HoroEditorGlobalDockContract PUBLIC_HEADERS Horo/Editor/IGlobalDockPane.h)
horo_configure_target_header_boundary(HoroEditorAiAuthoringTypesInternal)
horo_configure_target_header_boundary(HoroEditorAiAuthoringWidgetsInternal)
horo_editor_dock_targets(_horo_dock_boundary_targets)
foreach(target IN LISTS _horo_dock_boundary_targets)
    horo_configure_target_header_boundary("${target}")
endforeach()
horo_configure_target_header_boundary(HoroEditorMenuPlatformInternal)
horo_configure_target_header_boundary(HoroEditorAssetImportModal PUBLIC_HEADERS Horo/Editor/AssetImportModal.h)
horo_configure_target_header_boundary(HoroBuiltinAssetImportersInternal)
horo_configure_target_header_boundary(HoroGuiScreenHostSupportInternal)
horo_configure_target_header_boundary(HoroEditorStartupScreens PUBLIC_HEADERS Horo/Editor/StartupScreenFactories.h)
horo_configure_target_header_boundary(HoroEditorScreenProductAdaptersInternal)
horo_configure_target_header_boundary(HoroGuiScreenHost PUBLIC_HEADERS
    Horo/Editor/GuiScreen.h
    Horo/Editor/GuiScreenHost.h
    Horo/Editor/ScreenRegistry.h)
horo_configure_target_header_boundary(HoroGui PUBLIC_HEADERS
    Horo/Editor/XRSimulatorPanel.h
    Horo/Editor/DefaultScreenFactories.h
    Horo/Editor/DefaultWorkspacePanels.h
)

horo_configure_target_header_boundary(HoroExtensionLuaBindings PUBLIC_HEADERS
    Horo/Extensions/LuaExtensionServiceBinding.h
)

horo_configure_target_header_boundary(HoroExtensionSchema PUBLIC_HEADERS
    Horo/Extensions/ExtensionCapabilityAdmission.h
    Horo/Extensions/ExtensionErrors.h
    Horo/Extensions/ExtensionModuleRole.h
    Horo/Extensions/ScriptExportDescriptor.h
)
horo_configure_target_header_boundary(HoroExtensionEditorForms PUBLIC_HEADERS
    Horo/Extensions/EditorThemeTokens.h
    Horo/Extensions/EditorUiForm.h
)
horo_configure_target_header_boundary(HoroExtensionEditorIcons PUBLIC_HEADERS
    Horo/Extensions/EditorSvgIcon.h
)
horo_configure_target_header_boundary(HoroExtensionMarketplace PUBLIC_HEADERS
    Horo/Extensions/ExtensionMarketplace.h
)
horo_configure_target_header_boundary(HoroExtensions PUBLIC_HEADERS
    Horo/Extensions/ExtensionServiceAbi.h
    Horo/Extensions/NativeExtensionServiceHost.h
    Horo/Extensions/ApplicationCapabilityRegistry.h
    Horo/Extensions/AssetCookerRegistry.h
    Horo/Extensions/BackendOperationRegistry.h
    Horo/Extensions/BackendServiceRegistry.h
    Horo/Extensions/ExtensionAbi.h
    Horo/Extensions/EditorActivityAbi.h
    Horo/Extensions/EditorActivityHost.h
    Horo/Extensions/EditorPageDefinition.h
    Horo/Extensions/EditorPageHost.h
    Horo/Extensions/EditorViewportHost.h
    Horo/Extensions/EditorViewportAbi.h
    Horo/Extensions/EditorInspectorHost.h
    Horo/Extensions/EditorPageAbi.h
    Horo/Extensions/EditorInspectorAbi.h
    Horo/Extensions/ExtensionAbiConformance.h
    Horo/Extensions/ExtensionActivationState.h
    Horo/Extensions/EditorSurfaceDescriptor.h
    Horo/Extensions/EditorSurfaceContext.h
    Horo/Extensions/EditorSurfaceRegistry.h
    Horo/Extensions/EditorCommandRegistry.h
    Horo/Extensions/ExtensionDiscovery.h
    Horo/Extensions/ExtensionInventory.h
    Horo/Extensions/ExtensionManager.h
    Horo/Extensions/ExtensionRetirement.h
    Horo/Extensions/ExtensionManifest.h
    Horo/Extensions/ExtensionModuleResolution.h
    Horo/Extensions/ExtensionPlatformProvider.h
    Horo/Extensions/HeadlessExtensionHost.h
    Horo/Extensions/PipelineStepRegistry.h
    Horo/Extensions/ProcessObserverRegistry.h
    Horo/Extensions/ProjectValidatorRegistry.h
    Horo/Extensions/ScriptInvocation.h
    Horo/Extensions/ScriptCapabilityContext.h
    Horo/Extensions/ScriptValue.h
    Horo/Extensions/ToolchainProviderRegistry.h
)


horo_configure_target_header_boundary(HoroHostErrors PUBLIC_HEADERS
    Horo/Hosts/ErrorTranslation.h)

horo_configure_target_header_boundary(HoroUiAnimationRuntimeIntegration PUBLIC_HEADERS
    Horo/Runtime/UiAnimationRuntimeParticipant.h)

horo_configure_target_header_boundary(HoroPCGSceneAdapter PUBLIC_HEADERS
    Horo/PCGScene/SceneOutputAdapter.h
)

horo_configure_target_header_boundary(HoroGameplayAiIntegration PUBLIC_HEADERS
    Horo/Gameplay/GameplayAiContext.h
    Horo/Gameplay/TacticalCover.h
)

horo_configure_target_header_boundary(HoroGameplayAiScriptBridge PUBLIC_HEADERS
    Horo/Gameplay/GameplayAiScriptBridge.h
)

horo_configure_target_header_boundary(HoroPCGSceneBake PUBLIC_HEADERS
    Horo/PCGScene/SceneBake.h
)

horo_configure_target_header_boundary(HoroWorldCookIntegration PUBLIC_HEADERS Horo/WorldCook/WorldCookPublication.h)
horo_configure_target_header_boundary(HoroPackageApplication PUBLIC_HEADERS Horo/Application/PackageApplication.h)
horo_configure_target_header_boundary(HoroPackageOperationContracts PUBLIC_HEADERS
    Horo/Application/PackageOperationAccess.h
    Horo/Application/PackageOperationTypes.h
)
horo_configure_target_header_boundary(HoroCliPackageAdapters PUBLIC_HEADERS Horo/Cli/PackageCommands.h)
horo_configure_target_header_boundary(HoroMcpPackageAdapters PUBLIC_HEADERS Horo/Mcp/PackageTools.h)
horo_configure_target_header_boundary(HoroEditorPackageAdapters PUBLIC_HEADERS Horo/Editor/PackageModalSession.h)

horo_configure_target_header_boundary(HoroProjectPhysicsCapture PUBLIC_HEADERS
    Horo/Application/ProjectPhysicsCapture.h
)

horo_configure_target_header_boundary(HoroPhysicsTriggerVolumeHost PUBLIC_HEADERS
    Horo/Application/PhysicsTriggerVolumeHost.h
)

horo_configure_target_header_boundary(HoroProjectSurfaceSettings PUBLIC_HEADERS Horo/Application/ProjectSurfaceSettings.h)
horo_configure_target_header_boundary(HoroProjectCollisionSettings PUBLIC_HEADERS
    Horo/Application/ProjectCollisionSettings.h
)

horo_configure_target_header_boundary(HoroCliNavigationAdapters PUBLIC_HEADERS Horo/Cli/NavigationCommands.h)
horo_configure_target_header_boundary(HoroMcpNavigationAdapters PUBLIC_HEADERS Horo/Mcp/NavigationTools.h)

horo_configure_target_header_boundary(HoroUiStyleWorkspaceApplication PUBLIC_HEADERS
    Horo/Application/UiStyleWorkspace.h
)
horo_configure_target_header_boundary(HoroWorldBakeProjectCapture PUBLIC_HEADERS Horo/Application/WorldBakeProjectCapture.h)
horo_configure_target_header_boundary(HoroWorldBakeApplication PUBLIC_HEADERS Horo/Application/WorldBakeApplication.h)


horo_configure_target_header_boundary(HoroShaderHotReload PUBLIC_HEADERS
    Horo/Application/ShaderHotReloadService.h)

horo_configure_target_header_boundary(HoroScriptModuleRuntime PUBLIC_HEADERS
    Horo/Extensions/ScriptModuleRuntime.h
    Horo/Extensions/ScriptRuntimeBackendBinding.h
)
horo_configure_target_header_boundary(HoroLuaScriptModuleRuntime PUBLIC_HEADERS
    Horo/Extensions/LuaScriptModuleRuntime.h
)
horo_configure_target_header_boundary(HoroJavaScriptModuleRuntime PUBLIC_HEADERS
    Horo/Extensions/JavaScriptModuleRuntime.h
)
horo_configure_target_header_boundary(HoroScriptModuleHost)


horo_configure_target_header_boundary(HoroPrefabOverrides PUBLIC_HEADERS
    Horo/Prefab/PrefabOverrideBaseline.h
    Horo/Prefab/PrefabOverrideOperations.h
)
horo_configure_target_header_boundary(HoroPrefabPersistence PUBLIC_HEADERS
    Horo/Prefab/PrefabPersistentState.h
    Horo/Prefab/PrefabPersistentCodec.h
    Horo/Prefab/PrefabRestoreEntities.h
)

horo_verify_public_header_inventory()
if(NOT CMAKE_SCRIPT_MODE_FILE)
    horo_write_forwarded_header_inventory()
    message(STATUS "Target-specific public header inventory is complete")
endif()
