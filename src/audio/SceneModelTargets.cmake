add_library(HoroAudioSceneModel STATIC
        audio/api/AudioSoundReference.cpp
        audio/api/AudioErrors.cpp
        audio/api/AudioFailureErrors.cpp
)
add_library(HoroEngine::AudioSceneModel ALIAS HoroAudioSceneModel)
target_compile_features(HoroAudioSceneModel PUBLIC cxx_std_20)
target_link_libraries(HoroAudioSceneModel PUBLIC HoroEngine::FoundationCore HoroEngine::AssetIdentity)
