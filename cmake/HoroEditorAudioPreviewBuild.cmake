horo_add_isolated_sources(
    cmake/AssetIdentityTargets.cmake
    cmake/AssetCatalogTargets.cmake
    security/SecureMemoryTargets.cmake
    audio/SceneModelTargets.cmake
    runtime/ui/CaptionTargets.cmake
    audio/CoreTargets.cmake
    audio/BackendSupportTargets.cmake
    audio/FrontendTargets.cmake
    editor/core/workspace/CommandContractTargets.cmake
    editor/audio/PreviewTargets.cmake)

horo_verify_isolated_links(HoroEditorAudioPreview
    HoroAudioFrontend HoroAudioBackendContract HoroAudioVoiceRender
    HoroCaptionTransport HoroAudioPlayback HoroAudioMixer HoroAudioDsp HoroAudioCommands HoroAudioMemory HoroAudioSafetyHooks
    HoroAudioApi HoroAudioAuthoringModel HoroAudioSceneModel HoroSecureMemory
    HoroAssetIdentity HoroAssetCatalog HoroAssetRegistrySnapshot HoroWorkspaceCommandContracts HoroFoundation
    nlohmann_json)

horo_add_isolated_tests(cmake/HoroAudioEditorPreviewTests.cmake)
