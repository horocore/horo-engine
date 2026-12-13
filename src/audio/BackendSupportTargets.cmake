add_library(HoroAudioBackendContract INTERFACE)
target_compile_features(HoroAudioBackendContract INTERFACE cxx_std_20)
target_include_directories(HoroAudioBackendContract INTERFACE
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/audio/backend/include>")
target_link_libraries(HoroAudioBackendContract INTERFACE HoroEngine::AudioApi)

add_library(HoroAudioMiddlewareOutput STATIC audio/backend/AudioMiddlewareOutput.cpp)
target_compile_features(HoroAudioMiddlewareOutput PUBLIC cxx_std_20)
target_link_libraries(HoroAudioMiddlewareOutput PUBLIC HoroAudioBackendContract HoroEngine::AudioMetrics)

add_library(HoroAudioCaptureBuffer STATIC
        audio/capture/AudioCaptureBuffer.cpp
        audio/capture/AudioCaptureMonitor.cpp)
target_compile_features(HoroAudioCaptureBuffer PUBLIC cxx_std_20)
target_include_directories(HoroAudioCaptureBuffer PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/audio/capture/include>")
target_link_libraries(HoroAudioCaptureBuffer PUBLIC HoroEngine::AudioApi PRIVATE HoroEngine::SecureMemory)

# Build-tree-only hook boundary shared by backend callback scopes and Horo-owned audio operations.
add_library(HoroAudioSafetyHooks STATIC
        audio/safety/AudioCallbackSafetyHooks.cpp
)
target_compile_features(HoroAudioSafetyHooks PUBLIC cxx_std_20)
target_include_directories(HoroAudioSafetyHooks PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/audio/safety/include>")

add_library(HoroAudioWatchdog STATIC
        audio/backend/AudioCallbackWatchdog.cpp
)
target_compile_features(HoroAudioWatchdog PUBLIC cxx_std_20)
target_link_libraries(HoroAudioWatchdog PUBLIC HoroAudioBackendContract HoroAudioSafetyHooks)

add_library(HoroAudioNull STATIC
        audio/backend/null/NullAudioBackend.cpp
)
add_library(HoroEngine::AudioNull ALIAS HoroAudioNull)
target_compile_features(HoroAudioNull PUBLIC cxx_std_20)
target_include_directories(HoroAudioNull PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/audio/backend/null/include>")
target_link_libraries(HoroAudioNull PUBLIC HoroAudioBackendContract HoroEngine::AudioCommands PRIVATE HoroAudioWatchdog)
