# Shared UI components and controls, independent of the graphical host.

# Non-installed, narrow observation seam; source IDs and framework hooks stay inside GUI composition/tests.
add_library(HoroEditorControlMetadataInternal INTERFACE)
target_include_directories(HoroEditorControlMetadataInternal INTERFACE "${CMAKE_CURRENT_LIST_DIR}/accessibility")
target_link_libraries(HoroEditorControlMetadataInternal INTERFACE HoroEngine::UiAccessibilityTypes)
add_library(HoroEditorDesignSystem STATIC
        "${CMAKE_CURRENT_LIST_DIR}/accessibility/EditorControlMetadata.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/controls/EditorUiComponents.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/icons/EditorIcons.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/theme/EditorTheme.cpp")
add_library(HoroEngine::EditorDesignSystem ALIAS HoroEditorDesignSystem)
target_compile_features(HoroEditorDesignSystem PUBLIC cxx_std_20)
target_link_libraries(HoroEditorDesignSystem PUBLIC HoroThirdParty::ImGui
    PRIVATE HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroEngine::Foundation HoroEngine::InputPresentation
    HoroFoundationJsonInternal nlohmann_json::nlohmann_json)

add_library(HoroEditorSequenceTimeline STATIC "${CMAKE_CURRENT_LIST_DIR}/timeline/SequenceTimelineControl.cpp")
add_library(HoroEngine::EditorSequenceTimeline ALIAS HoroEditorSequenceTimeline)
target_compile_features(HoroEditorSequenceTimeline PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSequenceTimeline PUBLIC HoroEngine::EditorDesignSystem HoroEngine::EditorSequenceTimelineModel)
