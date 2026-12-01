add_library(HoroEditorSourceInteraction STATIC editor/core/source_document/services/SourceEditingPlan.cpp)
add_library(HoroEngine::EditorSourceInteraction ALIAS HoroEditorSourceInteraction)
target_compile_features(HoroEditorSourceInteraction PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSourceInteraction
    PUBLIC HoroEngine::EditorSourceSnapshots
    PRIVATE HoroEngine::Foundation)
