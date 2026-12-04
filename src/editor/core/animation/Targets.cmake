add_library(HoroEditorAnimationDocument STATIC
    editor/core/animation/AnimationGraphDocument.cpp
    editor/core/animation/AnimationGraphDocumentBounds.cpp)
add_library(HoroEngine::EditorAnimationDocument ALIAS HoroEditorAnimationDocument)
set_target_properties(HoroEditorAnimationDocument PROPERTIES EXPORT_NAME AnimationDocument)
target_compile_features(HoroEditorAnimationDocument PUBLIC cxx_std_20)
target_link_libraries(HoroEditorAnimationDocument
    PUBLIC HoroEngine::AnimationGraphSourceCodec HoroEngine::WorkspaceCommandContracts
    PRIVATE HoroEngine::EditorSemanticHistory)
