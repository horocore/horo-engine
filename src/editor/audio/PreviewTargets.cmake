add_library(HoroEditorAudioPreview STATIC
    editor/audio/AudioEditorDocument.cpp
    editor/audio/AudioComponentPreview.cpp)
add_library(HoroEngine::EditorAudioPreview ALIAS HoroEditorAudioPreview)
target_compile_features(HoroEditorAudioPreview PUBLIC cxx_std_20)
target_link_libraries(HoroEditorAudioPreview PUBLIC
    HoroEngine::AudioFrontend HoroEngine::AudioSceneModel HoroEngine::AssetCatalog
    HoroEngine::WorkspaceCommandContracts)
