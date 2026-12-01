add_library(HoroEditorSourceReviewInternal STATIC
    editor/source_editor/SourceReviewApplication.cpp
    editor/source_editor/SourceReviewHistory.cpp)
target_compile_features(HoroEditorSourceReviewInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSourceReviewInternal
    PUBLIC HoroEngine::EditorChangeProposals HoroEngine::Foundation
    PRIVATE HoroEngine::AssetSourcePublication HoroEngine::EditorWorkspaceLayout HoroEngine::ProjectMutationGuard)

set(_horo_source_review_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-source-review")
foreach(header SourceReviewApplication.h SourceReviewCommand.h SourceReviewHistory.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_source_review_headers}/editor/source_editor/${header}")
endforeach()
target_include_directories(HoroEditorSourceReviewInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_source_review_headers}>")
