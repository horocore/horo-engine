add_executable(HoroMixerDocumentTests unit/editor/MixerAssetDocumentTests.cpp)
target_link_libraries(HoroMixerDocumentTests PRIVATE HoroEngine::EditorMixerDocument)
add_dependencies(HoroMixerDocumentTests HoroEditorMixerDocumentPublicHeaderConsumer HoroAudioAuthoringModelPublicHeaderConsumer)
# The isolated editor core owns document semantics. Full headless builds can also render the edited graph.
if(TARGET HoroEngine::AudioMixer)
    target_sources(HoroMixerDocumentTests PRIVATE
        support/AllocationProbe.cpp
        unit/runtime/audio/MixerDocumentWorkflowTests.cpp)
    target_include_directories(HoroMixerDocumentTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
    target_link_libraries(HoroMixerDocumentTests PRIVATE HoroEngine::AudioMixer Threads::Threads)
endif()
horo_register_catch_test(HoroMixerDocumentTests
    LABELS "unit;editor;audio;headless"
    WINDOWS_FOCUSED_OWNER HoroEditorMixerDocument)
