add_library(HoroEditorAudioPreview STATIC
    editor/audio/AudioEditorDocument.cpp
    editor/audio/AudioComponentPreview.cpp)
add_library(HoroEngine::EditorAudioPreview ALIAS HoroEditorAudioPreview)
target_compile_features(HoroEditorAudioPreview PUBLIC cxx_std_20)
target_link_libraries(HoroEditorAudioPreview PUBLIC
    HoroEngine::AudioFrontend HoroEngine::AudioSceneModel HoroEngine::AssetCatalog
    HoroEngine::WorkspaceCommandContracts)

# Document editing uses the editor history owner. The isolated playback preview has no history dependency.
if(TARGET HoroEditorSemanticHistory)
    add_library(HoroEditorAudioAuthoring STATIC
        editor/audio/AdaptiveMusicDocument.cpp
        editor/audio/AudioClipDocument.cpp
        editor/audio/MixerPanelSession.cpp
        editor/audio/SoundGeneratorDocument.cpp)
    add_library(HoroEngine::EditorAudioAuthoring ALIAS HoroEditorAudioAuthoring)
    target_compile_features(HoroEditorAudioAuthoring PUBLIC cxx_std_20)
    target_link_libraries(HoroEditorAudioAuthoring
        PUBLIC HoroEngine::AudioCommands HoroEngine::AudioDsp HoroEngine::AudioImport HoroEngine::WorkspaceCommandContracts
            HoroEngine::AudioFrontend HoroEngine::AudioMixer HoroEngine::EditorMixerDocument
        PRIVATE HoroEngine::EditorSemanticHistory)
endif()
