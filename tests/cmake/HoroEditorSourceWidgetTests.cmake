add_executable(HoroSourceEditorWidgetTests
    unit/editor/SourceDocumentViewTests.cpp
    unit/editor/SourceEditorWidgetTests.cpp
    unit/editor/SourceEditorHighlightingTests.cpp
    unit/editor/SourceReviewOverlayTests.cpp)
target_compile_features(HoroSourceEditorWidgetTests PRIVATE cxx_std_20)
target_include_directories(HoroSourceEditorWidgetTests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/editor/source_editor ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(HoroSourceEditorWidgetTests PRIVATE HoroEditorSourceWidgetInternal HoroEditorSourceDocumentViewInternal
    HoroEditorInputActionsInternal HoroEditorLanguageResultInternal HoroEngine::EditorChangeProposals HoroEngine::EditorDataBus
    HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization HoroEngine::EditorSettings
    HoroEngine::EditorSettingsStore HoroEngine::Input HoroEngine::Foundation HoroThirdParty::Zep)
horo_register_catch_test(HoroSourceEditorWidgetTests LABELS "unit;editor;source;headless;sonar-coverage")
