add_library(HoroEditorSourceWidgetInternal STATIC
    editor/source_editor/SourceWidgetPlatform.cpp
    editor/source_editor/SourceWidgetDisplay.cpp
    editor/source_editor/SourceWidgetText.cpp
    editor/source_editor/SourceEditorSession.cpp
    editor/source_editor/SourceEditorTools.cpp
    editor/source_editor/SourceEditorWidget.cpp
    editor/source_editor/SourceReviewOverlay.cpp
)
target_compile_features(HoroEditorSourceWidgetInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSourceWidgetInternal
    PUBLIC HoroEditorSourcePresentationInternal HoroEditorPresentationContracts
        HoroEngine::EditorSourceDocuments HoroEngine::WorkspaceCommandContracts
    PRIVATE HoroEditorInputActionsInternal HoroEditorLanguageResultInternal HoroEngine::EditorChangeProposals HoroEngine::EditorDesignSystem
        HoroEngine::EditorLocalization HoroEngine::EditorSettings HoroEngine::EditorSettingsStore
        HoroEngine::Foundation HoroThirdParty::ImGui HoroThirdParty::Zep)

set(_horo_source_widget_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-source-widget")
foreach(header SourceEditorSession.h SourceEditorTools.h SourceEditorWidget.h SourceReviewOverlay.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_source_widget_headers}/editor/source_editor/${header}")
endforeach()
target_include_directories(HoroEditorSourceWidgetInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_source_widget_headers}>")
