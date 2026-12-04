add_library(HoroEditorSourceSnapshots STATIC
    editor/core/source_document/SourceDocumentSnapshot.cpp
    editor/core/source_document/SourceDocumentErrors.cpp
    editor/core/source_document/SourceEditBatch.cpp)
add_library(HoroEngine::EditorSourceSnapshots ALIAS HoroEditorSourceSnapshots)
target_compile_features(HoroEditorSourceSnapshots PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSourceSnapshots PUBLIC HoroEngine::WorkspaceCommandContracts)
