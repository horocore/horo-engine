find_package(Threads REQUIRED)

target_sources(HoroAudioApiPublicHeaderConsumer PRIVATE support/AudioStreamingFactoryPublicContract.cpp)
target_sources(HoroAudioSceneModelPublicHeaderConsumer PRIVATE support/AudioSpatialPublicContract.cpp)

set(audio_test_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/audio-core")
horo_forward_build_header("${PROJECT_SOURCE_DIR}/src/audio/api/AudioMiddlewareBanks.h"
    "${audio_test_headers}/AudioMiddlewareBanks.h")
horo_forward_build_header("${PROJECT_SOURCE_DIR}/src/audio/api/AudioMiddlewareContribution.h"
    "${audio_test_headers}/AudioMiddlewareContribution.h")
horo_forward_build_header("${PROJECT_SOURCE_DIR}/src/audio/api/AudioMiddlewareEventBridge.h"
    "${audio_test_headers}/AudioMiddlewareEventBridge.h")
horo_forward_build_header("${PROJECT_SOURCE_DIR}/src/audio/api/AudioHandleRegistry.h"
    "${audio_test_headers}/AudioHandleRegistry.h")
horo_forward_build_header("${PROJECT_SOURCE_DIR}/src/audio/api/AudioStreamState.h"
    "${audio_test_headers}/AudioStreamState.h")
horo_forward_build_header("${PROJECT_SOURCE_DIR}/src/audio/resampling/ResamplerKernel.h"
    "${audio_test_headers}/ResamplerKernel.h")

add_executable(HoroAudioSceneModelTests unit/runtime/audio/AudioSoundReferenceTests.cpp)
target_link_libraries(HoroAudioSceneModelTests PRIVATE HoroEngine::AudioSceneModel Catch2::Catch2WithMain)
add_dependencies(HoroAudioSceneModelTests HoroAudioSceneModelPublicHeaderConsumer)
horo_register_catch_test(HoroAudioSceneModelTests LABELS "unit;audio;headless;ci-windows;sonar-coverage")

add_executable(HoroAudioApiTests
        support/AllocationProbe.cpp
        unit/runtime/audio/AudioAcousticQueryTests.cpp
        unit/runtime/audio/AudioAcousticDebugTests.cpp
        unit/runtime/audio/AudioMiddlewareVoiceBudgetTests.cpp
        unit/runtime/audio/AudioMiddlewareEventBridgeTests.cpp
        unit/runtime/audio/AudioMiddlewareBanksTests.cpp
        unit/runtime/audio/AudioMiddlewareContributionTests.cpp
        unit/runtime/audio/AudioAcousticGeometryTests.cpp
        unit/runtime/audio/AudioAcousticBakeTests.cpp
        unit/runtime/audio/AudioAcousticPathsTests.cpp
        unit/runtime/audio/AudioRoomTopologyTests.cpp
        unit/runtime/audio/AudioRaycastOcclusionTests.cpp
        unit/runtime/audio/AudioAcousticMaterialTests.cpp
        unit/runtime/audio/AudioAssetSchemaTests.cpp
        unit/runtime/audio/AudioBuildDiagnosticsTests.cpp
        unit/runtime/audio/MixerAssetSchemaTests.cpp
        unit/runtime/audio/AudioStreamDecoderTests.cpp
        unit/runtime/audio/AudioCodecProviderTests.cpp
        unit/runtime/audio/AudioStreamingServiceTests.cpp
        unit/runtime/audio/AudioStreamingCancellationTests.cpp
        unit/runtime/audio/AudioStreamingControlTests.cpp
        unit/runtime/audio/AudioBackendCapabilitiesTests.cpp
        unit/runtime/audio/AudioCallbackEventsTests.cpp
        unit/runtime/audio/AudioDeviceDiscoveryTests.cpp
        unit/runtime/audio/AudioDeviceNegotiationTests.cpp
        unit/runtime/audio/AudioDeviceTimingTests.cpp
        unit/runtime/audio/AudioFormatTests.cpp
        unit/runtime/audio/AudioFailureRecoveryTests.cpp
        unit/runtime/audio/AudioMediaFormatRegistryTests.cpp
        unit/runtime/audio/AudioIdentityTests.cpp
        unit/runtime/audio/AudioResamplerPlanTests.cpp
        unit/runtime/audio/AudioPlaybackRequestTests.cpp
        unit/runtime/audio/AudioPlanarBlockTests.cpp
        unit/runtime/audio/AudioConcurrencyGroupTests.cpp
        unit/runtime/audio/AudioVoiceAdmissionTests.cpp
        unit/runtime/audio/AudioVoiceStateMachineTests.cpp
)
target_include_directories(HoroAudioApiTests PRIVATE
        "${audio_test_headers}"
        ${PROJECT_SOURCE_DIR}/tests/support
)
target_compile_features(HoroAudioApiTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioApiTests PRIVATE HoroEngine::AudioApi)
horo_register_catch_test(HoroAudioApiTests LABELS "unit;audio;headless")

add_executable(HoroAudioBackendContractTests
        support/AllocationProbe.cpp
        unit/runtime/audio/AudioBackendContractTests.cpp
        unit/runtime/audio/AudioMiddlewareOutputTests.cpp
        unit/runtime/audio/AudioCaptureBufferTests.cpp
        unit/runtime/audio/AudioCaptureMonitorTests.cpp
)
target_compile_features(HoroAudioBackendContractTests PRIVATE cxx_std_20)
target_include_directories(HoroAudioBackendContractTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroAudioBackendContractTests PRIVATE HoroAudioMiddlewareOutput HoroAudioBackendContract HoroAudioCaptureBuffer Threads::Threads)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(HoroAudioBackendContractTests PRIVATE unit/runtime/audio/NativeAudioCallbackTests.cpp)
    if(TARGET HoroAudioNativeRuntime)
        target_link_libraries(HoroAudioBackendContractTests PRIVATE HoroAudioNativeRuntime)
    else()
        # Exercise the shared PCM adapter without a PipeWire SDK or daemon.
        target_sources(HoroAudioBackendContractTests PRIVATE
            ${PROJECT_SOURCE_DIR}/src/audio/backend/native/NativeAudioBackend.cpp
            ${PROJECT_SOURCE_DIR}/src/audio/backend/native/NativeAudioNegotiation.cpp)
        target_include_directories(HoroAudioBackendContractTests PRIVATE ${PROJECT_SOURCE_DIR}/src/audio/backend/native/include)
        target_link_libraries(HoroAudioBackendContractTests PRIVATE HoroAudioWatchdog)
    endif()
endif()
horo_register_catch_test(HoroAudioBackendContractTests LABELS "unit;audio;headless")
add_executable(HoroAudioWatchdogTests
        unit/runtime/audio/AudioCallbackWatchdogTests.cpp
)
target_compile_features(HoroAudioWatchdogTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioWatchdogTests PRIVATE HoroAudioWatchdog HoroEngine::AudioMetrics)
horo_register_catch_test(HoroAudioWatchdogTests LABELS "unit;audio;headless")
add_executable(HoroAudioRealtimeSafetyHarnessTests
        support/AllocationProbe.cpp
        unit/runtime/audio/AudioRealtimeSafetyHarnessTests.cpp
)
target_include_directories(HoroAudioRealtimeSafetyHarnessTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroAudioRealtimeSafetyHarnessTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioRealtimeSafetyHarnessTests PRIVATE
        HoroAudioWatchdog HoroEngine::AudioCommands HoroEngine::AudioDsp)
horo_register_catch_test(HoroAudioRealtimeSafetyHarnessTests LABELS "unit;audio;headless;realtime-safety")
add_executable(HoroAudioNullTests
        unit/runtime/audio/NullAudioBackendTests.cpp
)
target_compile_features(HoroAudioNullTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioNullTests PRIVATE HoroEngine::AudioNull)
horo_register_catch_test(HoroAudioNullTests LABELS "unit;audio;headless")
add_executable(HoroAudioDspTests
    unit/runtime/audio/AudioDSPNodeTests.cpp
    unit/runtime/audio/ResamplerKernelTests.cpp
    unit/runtime/audio/AudioResamplerTests.cpp
)
target_include_directories(HoroAudioDspTests PRIVATE "${audio_test_headers}")
target_compile_features(HoroAudioDspTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioDspTests PRIVATE HoroEngine::AudioDsp)
horo_register_catch_test(HoroAudioDspTests LABELS "unit;audio;headless")
target_sources(HoroAudioPlaybackPublicHeaderConsumer PRIVATE support/AudioRepeatedPlaybackPublicContract.cpp)
add_executable(HoroAudioPlaybackTests
    support/AllocationProbe.cpp
    unit/runtime/audio/AudioBackendAllocationProbe.cpp
    unit/runtime/audio/AudioVoicePlaybackTests.cpp
    unit/runtime/audio/AudioMusicPlaylistTests.cpp
    unit/runtime/audio/AudioMusicStemGroupTests.cpp
    unit/runtime/audio/AdaptiveMusicCheckpointTests.cpp
    unit/runtime/audio/AdaptiveMusicQualificationTests.cpp
    unit/runtime/audio/AudioVoiceCapacityExecutionTests.cpp
    unit/runtime/audio/AudioVoiceVirtualizationTests.cpp
    unit/runtime/audio/AudioVoicePlaybackTestFixture.h
    unit/runtime/audio/AudioRepeatedPlaybackTests.cpp
    unit/runtime/audio/AudioRepeatedPlaybackLifecycleTests.cpp
    unit/runtime/audio/AudioRepeatedPlaybackTestFixture.h
    unit/runtime/audio/AudioPlaybackTestSupport.h
)
target_include_directories(HoroAudioPlaybackTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroAudioPlaybackTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioPlaybackTests PRIVATE HoroEngine::AudioPlayback HoroEngine::AudioCommands HoroEngine::AudioNull)
horo_register_catch_test(HoroAudioPlaybackTests LABELS "unit;audio;headless")
target_sources(HoroAudioVoiceRenderPublicHeaderConsumer PRIVATE support/AudioVoiceRenderPublicContract.cpp)
add_executable(HoroAudioVoiceRenderTests
    support/AllocationProbe.cpp
    unit/runtime/audio/AudioBackendAllocationProbe.cpp
    unit/runtime/audio/AudioVoiceRenderRuntimeTests.cpp
    unit/runtime/audio/AudioDialogueTests.cpp
    unit/runtime/audio/GeneratorVoicePoolTests.cpp
    unit/runtime/audio/GeneratorQualificationTests.cpp
    unit/runtime/audio/AudioLocalizedVoiceTimingTests.cpp
    unit/runtime/audio/AudioVoiceRenderStreamTests.cpp
    unit/runtime/audio/AudioVoiceRenderNullTests.cpp
    unit/runtime/audio/AudioSoakTests.cpp
    unit/runtime/audio/AudioVoiceRenderTestFixture.h)
target_include_directories(HoroAudioVoiceRenderTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroAudioVoiceRenderTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioVoiceRenderTests PRIVATE HoroEngine::AudioVoiceRender HoroEngine::AudioNull HoroAudioSafetyHooks)
horo_register_catch_test(HoroAudioVoiceRenderTests LABELS "unit;audio;headless;realtime-safety")


target_sources(HoroAudioDspPublicHeaderConsumer PRIVATE support/CoreStereoSpatialPublicContract.cpp)
add_executable(HoroCoreAudioDspTests
    support/AllocationProbe.cpp
    unit/runtime/audio/CoreAudioDSPNodeTests.cpp
    unit/runtime/audio/SidechainDuckNodeTests.cpp
    unit/runtime/audio/AdvancedAudioDSPNodeTests.cpp
    unit/runtime/audio/OfflineTimeStretchTests.cpp
    unit/runtime/audio/ConvolutionReverbNodeTests.cpp
    unit/runtime/audio/AmbisonicDecoderTests.cpp
    unit/runtime/audio/AcousticReflectionRendererTests.cpp
    unit/runtime/audio/SpatialVoiceProviderTests.cpp
    unit/runtime/audio/SpatialObjectOutputTests.cpp
    unit/runtime/audio/AudioSpatialProviderRegistryTests.cpp
    unit/runtime/audio/HrtfVoiceTests.cpp
    unit/runtime/audio/SoundGeneratorCompilerTests.cpp
    unit/runtime/audio/GeneratorKernelsTests.cpp
    unit/runtime/audio/SpatialVoiceDebugTests.cpp
    unit/runtime/audio/SpeakerLayoutConverterTests.cpp
    unit/runtime/audio/CoreStereoSpatialRendererTests.cpp
)
target_include_directories(HoroCoreAudioDspTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroCoreAudioDspTests PRIVATE cxx_std_20)
target_link_libraries(HoroCoreAudioDspTests PRIVATE HoroEngine::AudioDsp HoroAudioSafetyHooks)
horo_register_catch_test(HoroCoreAudioDspTests LABELS "unit;audio;headless")
target_sources(HoroAudioMixerPublicHeaderConsumer PRIVATE support/MixerSnapshotPublicContract.cpp)
add_executable(HoroAudioMixerTests
        unit/runtime/audio/AdaptiveMusicRemixRenderTests.cpp
        unit/runtime/audio/MixerSnapshotRenderTests.cpp
        unit/runtime/audio/MixerSnapshotTests.cpp
        unit/runtime/audio/AudioAccessibilityMixTests.cpp
        unit/runtime/audio/AudioDSPPluginRegistryTests.cpp
        unit/runtime/audio/EnvironmentReverbTests.cpp
        unit/runtime/audio/SpatialEnvironmentDebugTests.cpp
        unit/runtime/audio/AudioProjectSettingsTests.cpp
        unit/runtime/audio/EnvironmentQualificationTests.cpp
        unit/runtime/audio/AdvancedAcousticQualificationTests.cpp
        unit/runtime/audio/MixerGraphCompilerTests.cpp
        unit/runtime/audio/MixerLatencyTests.cpp
        unit/runtime/audio/MixerGraphRuntimeTests.cpp
        unit/runtime/audio/MixerRenderPlanTests.cpp
        unit/runtime/audio/MixerSidechainTests.cpp
        unit/runtime/audio/MixerBusMeterTests.cpp
        unit/runtime/audio/AlgorithmicReverbNodeTests.cpp
        unit/runtime/audio/MixerTestFixture.h
        support/AllocationProbe.cpp)
target_include_directories(HoroAudioMixerTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroAudioMixerTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioMixerTests PRIVATE HoroEngine::AudioMixer HoroEngine::AudioDsp HoroAudioSafetyHooks Threads::Threads)
if(TARGET HoroEngine::Platform)
    add_executable(HoroMixerAllocationFailureWorker
            unit/runtime/audio/MixerAllocationFailureWorker.cpp
            support/AllocationProbe.cpp)
    target_include_directories(HoroMixerAllocationFailureWorker PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
    target_compile_features(HoroMixerAllocationFailureWorker PRIVATE cxx_std_20)
    target_link_libraries(HoroMixerAllocationFailureWorker PRIVATE HoroEngine::AudioMixer Catch2::Catch2)
    if(MSVC)
        target_compile_definitions(HoroMixerAllocationFailureWorker PRIVATE NOMINMAX)
        target_link_libraries(HoroMixerAllocationFailureWorker PRIVATE Dbghelp)
    endif()
    target_sources(HoroAudioMixerTests PRIVATE unit/runtime/audio/MixerProcessAllocationTests.cpp)
    target_link_libraries(HoroAudioMixerTests PRIVATE HoroEngine::Platform)
    target_compile_definitions(HoroAudioMixerTests PRIVATE
        HORO_MIXER_ALLOCATION_WORKER="$<TARGET_FILE:HoroMixerAllocationFailureWorker>")
    add_dependencies(HoroAudioMixerTests HoroMixerAllocationFailureWorker)
endif()
horo_register_catch_test(HoroAudioMixerTests LABELS "unit;audio;headless;realtime-safety")

add_executable(HoroAudioResamplerBenchmark EXCLUDE_FROM_ALL benchmarks/audio/ResamplerBenchmark.cpp)
target_compile_features(HoroAudioResamplerBenchmark PRIVATE cxx_std_20)
target_link_libraries(HoroAudioResamplerBenchmark PRIVATE HoroEngine::AudioDsp)

add_executable(HoroAudioMemoryTests unit/runtime/audio/AudioMemoryTests.cpp)
target_compile_features(HoroAudioMemoryTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioMemoryTests PRIVATE HoroEngine::AudioMemory)
horo_register_catch_test(HoroAudioMemoryTests LABELS "unit;audio;headless")
add_executable(HoroAudioCommandTests
    unit/runtime/audio/AudioClockTests.cpp
    unit/runtime/audio/AudioParameterAutomationTests.cpp
    unit/runtime/audio/AudioOutputPolicyTests.cpp
    unit/runtime/audio/AdaptiveMusicDefinitionTests.cpp
    unit/runtime/audio/AdaptiveMusicRemixTests.cpp
    unit/runtime/audio/AudioPlaybackEventBridgeTests.cpp
    unit/runtime/audio/AudioMusicTransitionTests.cpp
    unit/runtime/audio/AudioMusicClockTests.cpp
    unit/runtime/audio/AudioCommandTests.cpp
    unit/runtime/audio/AudioCommandBufferTests.cpp
    unit/runtime/audio/AudioCommandStagingTests.cpp
    unit/runtime/audio/AudioEventQueueTests.cpp
    unit/runtime/audio/AudioFocusPolicyTests.cpp
    unit/runtime/audio/AudioLifecycleReconcilerTests.cpp
    unit/runtime/audio/ScheduledAudioCommandBatchTests.cpp
    unit/runtime/audio/AudioZoneTests.cpp
)
target_compile_features(HoroAudioCommandTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioCommandTests PRIVATE HoroEngine::AudioCommands)
horo_register_catch_test(HoroAudioCommandTests LABELS "unit;audio;headless")
add_executable(HoroAudioMetricsTests
    support/AllocationProbe.cpp
    unit/runtime/audio/AudioMetricExtractionTests.cpp
    unit/runtime/audio/AudioProfilerCaptureTests.cpp
    unit/runtime/audio/AudioProfilerRefreshTests.cpp
    unit/runtime/audio/AudioMiddlewareStatsTests.cpp
    unit/runtime/audio/AudioMetricsTests.cpp
)
target_include_directories(HoroAudioMetricsTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroAudioMetricsTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioMetricsTests PRIVATE HoroEngine::AudioMetrics)
horo_register_catch_test(HoroAudioMetricsTests LABELS "unit;audio;headless")
