horo_add_isolated_sources(
    cmake/AssetIdentityTargets.cmake
    security/SecureMemoryTargets.cmake
    audio/SceneModelTargets.cmake
    runtime/ui/CaptionTargets.cmake
    audio/CoreTargets.cmake
    audio/BackendSupportTargets.cmake)
horo_verify_isolated_links(HoroAudioVoiceRender
    HoroCaptionTransport HoroAudioPlayback HoroAudioMixer HoroAudioDsp HoroAudioCommands HoroAudioMemory
    HoroAudioSafetyHooks HoroAudioApi HoroAudioAuthoringModel HoroAudioSceneModel
    HoroSecureMemory HoroAssetIdentity HoroFoundation)
add_custom_target(HoroAudioCore DEPENDS HoroAudioVoiceRender HoroAudioMetrics HoroAudioCaptureBuffer)
horo_add_isolated_tests(cmake/HoroAudioCoreTests.cmake)
