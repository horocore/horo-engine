add_executable(HoroAudioEditorPreviewTests
    support/AllocationProbe.cpp
    unit/runtime/audio/AudioBackendAllocationProbe.cpp
    unit/runtime/audio/AudioFrontendTests.cpp
    unit/runtime/audio/AudioCinematicTests.cpp
    unit/runtime/audio/AudioGeneratorControlTests.cpp
    unit/runtime/audio/AudioSaveStateTests.cpp
    unit/runtime/audio/AudioSaveAdapterTests.cpp
    unit/runtime/audio/AudioFrontendStreamTests.cpp
    unit/runtime/audio/AudioFrontendTestFixture.h)
target_include_directories(HoroAudioEditorPreviewTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroAudioEditorPreviewTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioEditorPreviewTests PRIVATE
    HoroEngine::AudioSaveIntegration
    HoroEngine::CinematicMediaBridge HoroEngine::EditorAudioPreview HoroAudioFrontendComposition HoroEngine::AudioNull)
add_dependencies(HoroAudioEditorPreviewTests
    HoroAudioSaveIntegrationPublicHeaderConsumer
    HoroAudioFrontendPublicHeaderConsumer HoroEditorAudioPreviewPublicHeaderConsumer)
horo_register_catch_test(HoroAudioEditorPreviewTests LABELS "unit;audio;editor;headless;lifecycle")

target_sources(HoroAudioFrontendPublicHeaderConsumer PRIVATE support/AudioFrontendPublicContract.cpp)
target_sources(HoroEditorAudioPreviewPublicHeaderConsumer PRIVATE support/AudioEditorDocumentPublicContract.cpp)

if(TARGET HoroEngine::EditorAudioAuthoring)
    add_executable(HoroAudioAuthoringTests
        support/AllocationProbe.cpp
        unit/runtime/audio/AudioBackendAllocationProbe.cpp
        unit/runtime/audio/AdaptiveMusicDocumentTests.cpp
        unit/runtime/audio/AudioClipDocumentTests.cpp
        unit/runtime/audio/MixerPanelSessionTests.cpp
        unit/runtime/audio/SoundGeneratorDocumentTests.cpp)
    target_include_directories(HoroAudioAuthoringTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
    target_compile_features(HoroAudioAuthoringTests PRIVATE cxx_std_20)
    target_link_libraries(HoroAudioAuthoringTests PRIVATE
        HoroEngine::EditorAudioAuthoring HoroAudioFrontendComposition HoroEngine::AudioNull)
    add_dependencies(HoroAudioAuthoringTests HoroEditorAudioAuthoringPublicHeaderConsumer)
    horo_register_catch_test(HoroAudioAuthoringTests LABELS "unit;audio;editor;headless")
endif()
