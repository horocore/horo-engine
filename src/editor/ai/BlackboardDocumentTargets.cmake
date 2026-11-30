add_library(HoroEditorAuthoringSourceMergeInternal INTERFACE)
set(_horo_authoring_merge_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-authoring-merge")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/document/AuthoringSourceMerge.h"
    "${_horo_authoring_merge_headers}/editor/document/AuthoringSourceMerge.h")
target_include_directories(HoroEditorAuthoringSourceMergeInternal INTERFACE "${_horo_authoring_merge_headers}")

add_library(HoroEditorBlackboardDocument STATIC editor/ai/BlackboardSchemaDocument.cpp)
add_library(HoroEngine::EditorBlackboardDocument ALIAS HoroEditorBlackboardDocument)
target_compile_features(HoroEditorBlackboardDocument PUBLIC cxx_std_20)
target_link_libraries(HoroEditorBlackboardDocument
    PUBLIC HoroEngine::AI HoroEngine::AssetIdentity HoroEngine::WorkspaceCommandContracts
    PRIVATE HoroEngine::AssetCore HoroEngine::AssetSourcePublication HoroEngine::ProjectMutationGuard
        HoroEngine::EditorSemanticHistory HoroEditorAuthoringSourceMergeInternal)
