include(editor/design_system/components/ExtensionFormResourceTargets.cmake)

set(_horo_inspector_contribution "editor/screens/workspace/panels/inspector/contributions")
add_library(HoroEditorInspectorContributionViewInternal STATIC "${_horo_inspector_contribution}/InspectorContributionPresentation.cpp")
target_compile_features(HoroEditorInspectorContributionViewInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorInspectorContributionViewInternal
    PUBLIC HoroEngine::ExtensionEditorForms
    PRIVATE HoroEditorExtensionFormResourcesInternal HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization
        HoroEditorNumberParsingInternal)

set(_horo_inspector_contribution_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/inspector-contribution-view")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_inspector_contribution}/InspectorContributionPresentation.h"
    "${_horo_inspector_contribution_headers}/${_horo_inspector_contribution}/InspectorContributionPresentation.h")
target_include_directories(HoroEditorInspectorContributionViewInternal PUBLIC "$<BUILD_INTERFACE:${_horo_inspector_contribution_headers}>")
