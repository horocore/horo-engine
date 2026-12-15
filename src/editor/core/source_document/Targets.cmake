include(editor/core/source_document/SnapshotTargets.cmake)
include(editor/core/source_document/InteractionTargets.cmake)

add_library(HoroEditorSourceDocuments STATIC
    editor/core/source_document/services/SourceFileOpenService.cpp
    editor/core/source_document/services/SourceEditingCommands.cpp
    editor/core/source_document/services/SourceLanguageSession.cpp
    editor/core/source_document/SourceDocumentService.cpp
    editor/core/source_document/SourceDocumentChanges.cpp
    editor/core/source_document/SourceDocumentBatchDisk.cpp
    editor/core/source_document/SourceDocumentMoves.cpp
    editor/core/source_document/SourceDocumentSave.cpp
    editor/core/source_document/SourceDocumentText.cpp
    editor/core/sequence/SequenceHistory.cpp
    editor/core/sequence/SequenceDocument.cpp)
add_library(HoroEngine::EditorSourceDocuments ALIAS HoroEditorSourceDocuments)
target_compile_features(HoroEditorSourceDocuments PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSourceDocuments
    PUBLIC HoroEngine::EditorSourceInteraction HoroEngine::EditorSequenceTimelineModel
    PRIVATE HoroEngine::Foundation)
