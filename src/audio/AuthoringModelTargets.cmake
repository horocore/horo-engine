add_library(HoroAudioAuthoringModel STATIC
    audio/api/AudioFormat.cpp
    audio/api/MixerAssetSchema.cpp)
add_library(HoroEngine::AudioAuthoringModel ALIAS HoroAudioAuthoringModel)
set_target_properties(HoroAudioAuthoringModel PROPERTIES EXPORT_NAME AudioAuthoringModel)
target_compile_features(HoroAudioAuthoringModel PUBLIC cxx_std_20)
target_link_libraries(HoroAudioAuthoringModel PUBLIC HoroEngine::AudioSceneModel HoroEngine::Foundation)
