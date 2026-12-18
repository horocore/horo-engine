add_library(HoroAudioFrontend STATIC
        audio/frontend/AudioFrontend.cpp
        audio/frontend/AudioCinematic.cpp
        audio/frontend/AudioGeneratorControl.cpp
        audio/frontend/AudioSaveState.cpp
        audio/frontend/AudioFrontendLifecycle.cpp)
add_library(HoroEngine::AudioFrontend ALIAS HoroAudioFrontend)
target_compile_features(HoroAudioFrontend PUBLIC cxx_std_20)
target_include_directories(HoroAudioFrontend PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/audio/frontend/include")
target_link_libraries(HoroAudioFrontend
        PUBLIC HoroEngine::AudioCommands
        PRIVATE HoroEngine::AudioVoiceRender HoroAudioBackendContract)

# Deliberate non-installed host-only composition; features see only AudioFrontend's public control API.
add_library(HoroAudioFrontendComposition INTERFACE)
target_include_directories(HoroAudioFrontendComposition INTERFACE
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/audio/frontend/include>")
target_link_libraries(HoroAudioFrontendComposition INTERFACE
        HoroEngine::AudioFrontend HoroEngine::AudioVoiceRender HoroAudioBackendContract)

# The host owns the save binding. Audio callback and device targets remain independent of Runtime Save.
add_library(HoroAudioSaveIntegration STATIC audio/frontend/AudioSaveAdapter.cpp audio/frontend/AudioSaveRecord.cpp)
add_library(HoroEngine::AudioSaveIntegration ALIAS HoroAudioSaveIntegration)
target_compile_features(HoroAudioSaveIntegration PUBLIC cxx_std_20)
target_link_libraries(HoroAudioSaveIntegration PUBLIC HoroEngine::AudioFrontend HoroEngine::Runtime)
