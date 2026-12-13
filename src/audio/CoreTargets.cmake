include("${CMAKE_CURRENT_LIST_DIR}/AuthoringModelTargets.cmake")

add_library(HoroAudioApi STATIC
        audio/api/AudioAcousticQuery.cpp
        audio/api/AudioAcousticDebug.cpp
        audio/api/AudioMiddlewareVoiceBudget.cpp
        audio/api/AudioFrontendFrame.cpp
        audio/api/AudioMiddlewareEventBridge.cpp
        audio/api/AudioMiddlewareBanks.cpp
        audio/api/AudioMiddlewareContribution.cpp
        audio/api/AudioAcousticGeometry.cpp
        audio/api/AudioAcousticBake.cpp
        audio/api/AudioAcousticPaths.cpp
        audio/api/AudioRoomTopology.cpp
        audio/api/AudioRaycastOcclusion.cpp
        audio/api/AudioAcousticMaterial.cpp
        audio/api/AudioAssetSchema.cpp
        audio/api/AudioBuildDiagnostics.cpp
        audio/api/AudioBackendCapabilities.cpp
        audio/api/AudioCallbackEvents.cpp
        audio/api/AudioDeviceDiscovery.cpp
        audio/api/AudioDeviceNegotiation.cpp
        audio/api/AudioDeviceTiming.cpp
        audio/api/AudioMediaFormatRegistry.cpp
        audio/api/AudioPlanarBlock.cpp
        audio/api/AudioFailureRecovery.cpp
        audio/api/AudioResamplerPlan.cpp
        audio/api/AudioPlaybackRequest.cpp
        audio/api/AudioStreamDecoder.cpp
        audio/api/AudioCodecProvider.cpp
        audio/api/AudioStreamDecoderErrors.cpp
        audio/api/AudioStreamingService.cpp
        audio/api/AudioExtensionLifetime.cpp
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
target_link_libraries(HoroAudioApi PUBLIC HoroEngine::Foundation HoroEngine::AssetIdentity HoroEngine::AudioSceneModel HoroEngine::AudioAuthoringModel)

add_library(HoroAudioDsp STATIC
        audio/api/AudioDSPNode.cpp
        audio/dsp/CoreAudioDSPNode.cpp
        audio/dsp/SidechainDuckNode.cpp
        audio/dsp/AdvancedAudioDSPNode.cpp
        audio/dsp/OfflineTimeStretch.cpp
        audio/dsp/ConvolutionReverbNode.cpp
        audio/dsp/AmbisonicDecoder.cpp
        audio/dsp/AcousticReflectionRenderer.cpp
        audio/dsp/DisjointAudioDSPStorage.h
        audio/dsp/SpatialVoiceProvider.cpp
        audio/dsp/SpatialObjectOutput.cpp
        audio/dsp/AudioSpatialProviderRegistry.cpp
        audio/dsp/HrtfVoice.cpp
        audio/dsp/SoundGeneratorCompiler.cpp
        audio/dsp/GeneratorKernels.cpp
        audio/dsp/AlgorithmicReverbNode.cpp
        audio/dsp/SpeakerLayoutConverter.cpp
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
    audio/playback/AudioMusicPlaylist.cpp
    audio/playback/AudioMusicStemGroup.cpp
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
        audio/commands/AudioOutputPolicy.cpp
        audio/commands/AdaptiveMusicDefinition.cpp
        audio/commands/AdaptiveMusicCheckpoint.cpp
        audio/commands/AdaptiveMusicRemix.cpp
        audio/commands/AdaptiveMusicSequence.cpp
        audio/commands/AdaptiveMusicPolicy.h
        audio/commands/AudioPlaybackEventBridge.cpp
        audio/commands/AudioMusicTransition.cpp
        audio/commands/AudioMusicClock.cpp
        audio/commands/AudioMusicValidation.h
        audio/commands/AudioCommands.cpp
        audio/commands/AudioCommandBuffer.cpp
        audio/commands/AudioCommandStaging.cpp
        audio/commands/AudioEventQueue.cpp
        audio/commands/AudioFocusPolicy.cpp
        audio/commands/AudioLifecycleReconciler.cpp
        audio/commands/ScheduledAudioCommandBatch.cpp
        audio/commands/AudioZones.cpp
)
add_library(HoroEngine::AudioCommands ALIAS HoroAudioCommands)
target_compile_features(HoroAudioCommands PUBLIC cxx_std_20)
target_link_libraries(HoroAudioCommands PUBLIC HoroEngine::AudioMemory PRIVATE HoroAudioSafetyHooks)

add_library(HoroAudioMixer STATIC
        audio/mixer/MixerAutomationProjection.cpp
        audio/mixer/MixerBusMeter.cpp
        audio/mixer/MixerSnapshot.cpp
        audio/mixer/AudioAccessibilityMix.cpp
        audio/mixer/AudioDSPPluginRegistry.cpp
        audio/mixer/EnvironmentReverb.cpp
        audio/mixer/SpatialEnvironmentDebug.cpp
        audio/mixer/AudioProjectSettings.cpp
        audio/mixer/MixerGraphCompiler.cpp
        audio/mixer/MixerCycleEvidence.cpp
        audio/mixer/MixerGraphRuntime.cpp
        audio/mixer/MixerRenderPlan.cpp
        audio/mixer/MixerPlanState.h
)
add_library(HoroEngine::AudioMixer ALIAS HoroAudioMixer)
target_compile_features(HoroAudioMixer PUBLIC cxx_std_20)
target_link_libraries(HoroAudioMixer PUBLIC HoroEngine::AudioDsp HoroEngine::AudioCommands HoroEngine::CaptionTransport)

add_library(HoroAudioVoiceRender STATIC
        audio/playback/AudioVoiceRenderRuntime.cpp
        audio/playback/AudioDialogue.cpp
        audio/playback/GeneratorVoicePool.cpp
        audio/playback/AudioLocalizedVoiceTiming.cpp
        audio/playback/AudioVoiceVirtualStream.cpp
        audio/playback/AudioVoiceRenderState.h)
add_library(HoroEngine::AudioVoiceRender ALIAS HoroAudioVoiceRender)
target_compile_features(HoroAudioVoiceRender PUBLIC cxx_std_20)
# Only these processing owners share the non-installed rational clock interface.
foreach(target IN ITEMS HoroAudioDsp HoroAudioPlayback HoroAudioVoiceRender)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/resampling/include")
endforeach()
target_link_libraries(HoroAudioVoiceRender PUBLIC HoroEngine::AudioPlayback HoroEngine::AudioMixer PRIVATE HoroEngine::SecureMemory)

add_library(HoroAudioMetrics STATIC
        audio/metrics/AudioMetricExtraction.cpp
        audio/metrics/AudioProfilerCapture.cpp
        audio/metrics/AudioMiddlewareStats.cpp
        audio/metrics/AudioMetrics.cpp
        audio/metrics/AudioMetricTelemetry.cpp
)
add_library(HoroEngine::AudioMetrics ALIAS HoroAudioMetrics)
target_compile_features(HoroAudioMetrics PUBLIC cxx_std_20)
target_link_libraries(HoroAudioMetrics PUBLIC HoroEngine::AudioCommands HoroEngine::Foundation)
