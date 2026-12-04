add_library(HoroEditorMixerDocument STATIC
    editor/core/audio/MixerAssetDocument.cpp
    editor/core/audio/MixerDocumentCommands.cpp)
add_library(HoroEngine::EditorMixerDocument ALIAS HoroEditorMixerDocument)
set_target_properties(HoroEditorMixerDocument PROPERTIES EXPORT_NAME MixerDocument)
target_compile_features(HoroEditorMixerDocument PUBLIC cxx_std_20)
target_link_libraries(HoroEditorMixerDocument
    PUBLIC HoroEngine::AudioAuthoringModel HoroEngine::WorkspaceCommandContracts
    PRIVATE HoroEngine::EditorSemanticHistory)
