# Shared UI components and controls, independent of the graphical host.
include(editor/widgets/LayoutTargets.cmake)
include(editor/widgets/icons/Targets.cmake)

# Non-installed, narrow observation seam; source IDs and framework hooks stay inside GUI composition/tests.
add_library(HoroEditorControlMetadataInternal INTERFACE)
target_include_directories(HoroEditorControlMetadataInternal INTERFACE "${CMAKE_CURRENT_LIST_DIR}/accessibility")
target_link_libraries(HoroEditorControlMetadataInternal INTERFACE HoroEngine::UiAccessibilityTypes)
add_library(HoroEditorDesignSystem STATIC
        "${CMAKE_CURRENT_LIST_DIR}/accessibility/EditorControlMetadata.cpp"
        "${CMAKE_CURRENT_LIST_DIR}/controls/EditorUiComponents.cpp")
add_library(HoroEngine::EditorDesignSystem ALIAS HoroEditorDesignSystem)
target_compile_features(HoroEditorDesignSystem PUBLIC cxx_std_20)
target_link_libraries(HoroEditorDesignSystem PUBLIC HoroEngine::EditorUiLayout HoroEngine::EditorIcons
    PRIVATE HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroEngine::Foundation HoroEngine::InputPresentation
    HoroFoundationJsonInternal nlohmann_json::nlohmann_json)

add_library(HoroEditorFormRowsInternal STATIC "${CMAKE_CURRENT_LIST_DIR}/controls/EditorUiFormRows.cpp")
target_compile_features(HoroEditorFormRowsInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorFormRowsInternal PUBLIC HoroEngine::EditorDesignSystem)
set(_horo_form_rows_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-form-rows")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/controls/EditorUiFormRows.h"
    "${_horo_form_rows_headers}/editor/widgets/controls/EditorUiFormRows.h")
target_include_directories(HoroEditorFormRowsInternal INTERFACE "$<BUILD_INTERFACE:${_horo_form_rows_headers}>")
