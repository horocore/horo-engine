add_library(HoroMcpEditorContextReviewInternal STATIC EXCLUDE_FROM_ALL EditorLocalAgentContext.cpp)
target_compile_features(HoroMcpEditorContextReviewInternal PUBLIC cxx_std_20)
set(context_headers "${CMAKE_CURRENT_BINARY_DIR}/context_include")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/EditorLocalAgentContext.h"
    "${context_headers}/EditorLocalAgentContext.h")
target_include_directories(HoroMcpEditorContextReviewInternal PUBLIC "$<BUILD_INTERFACE:${context_headers}>")
target_link_libraries(HoroMcpEditorContextReviewInternal
    PUBLIC HoroEditorAgentHistoryInternal HoroEditorAgentTurnInternal HoroEditorPresentationContracts
           HoroEngine::EditorSourceDocuments HoroEngine::WorkspaceCommandContracts HoroEngine::Foundation
    PRIVATE HoroMcpEditorAgentToolsInternal)

if(HORO_BUILD_EDITOR_GUI)
    add_library(HoroEditorLocalAgentHistoryViewInternal STATIC EXCLUDE_FROM_ALL EditorLocalAgentHistory.cpp)
    target_compile_features(HoroEditorLocalAgentHistoryViewInternal PUBLIC cxx_std_20)
    set(history_view_headers "${CMAKE_CURRENT_BINARY_DIR}/history_view_include")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/EditorLocalAgentHistory.h"
        "${history_view_headers}/EditorLocalAgentHistory.h")
    target_include_directories(HoroEditorLocalAgentHistoryViewInternal PUBLIC "$<BUILD_INTERFACE:${history_view_headers}>")
    target_link_libraries(HoroEditorLocalAgentHistoryViewInternal
        PUBLIC HoroEditorAgentHistoryInternal HoroEngine::EditorLocalization
        PRIVATE HoroEditorPresentationContracts HoroEngine::EditorDesignSystem)
endif()
