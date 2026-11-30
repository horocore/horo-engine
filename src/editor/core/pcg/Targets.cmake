add_library(HoroEditorPCGDocument STATIC
    editor/core/pcg/PCGDocumentErrors.cpp
    editor/core/pcg/PCGGraphAuthoring.cpp
    editor/core/pcg/PCGGraphDocument.cpp)
add_library(HoroEngine::EditorPCGDocument ALIAS HoroEditorPCGDocument)
set_target_properties(HoroEditorPCGDocument PROPERTIES EXPORT_NAME PCGDocument)
target_compile_features(HoroEditorPCGDocument PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPCGDocument
    PUBLIC HoroEngine::PCG HoroEngine::AssetSourcePublication HoroEngine::WorkspaceCommandContracts HoroEngine::EditorSemanticHistory
    PRIVATE HoroEngine::ProjectMutationGuard)

add_library(HoroEditorPCGDocumentSessions STATIC
    editor/core/pcg/PCGGraphDocumentService.cpp
    editor/core/pcg/PCGPreviewSession.cpp)
add_library(HoroEngine::EditorPCGDocumentSessions ALIAS HoroEditorPCGDocumentSessions)
set_target_properties(HoroEditorPCGDocumentSessions PROPERTIES EXPORT_NAME PCGDocumentSessions)
target_compile_features(HoroEditorPCGDocumentSessions PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPCGDocumentSessions PUBLIC HoroEngine::EditorPCGDocument HoroEngine::EditorDocumentRecovery)

add_library(HoroPCGSceneBake STATIC editor/core/pcg/PCGSceneBake.cpp)
add_library(HoroEngine::PCGSceneBake ALIAS HoroPCGSceneBake)
set_target_properties(HoroPCGSceneBake PROPERTIES EXPORT_NAME PCGSceneBake)
target_compile_features(HoroPCGSceneBake PUBLIC cxx_std_20)
target_link_libraries(HoroPCGSceneBake PUBLIC
    HoroEngine::PCGSceneAdapter HoroEngine::EditorPCGDocument HoroEngine::EditorSceneDocument)
