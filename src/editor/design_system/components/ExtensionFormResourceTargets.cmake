include_guard(DIRECTORY)

set(_horo_extension_form_resources "editor/design_system/components")
add_library(HoroEditorExtensionFormResourcesInternal STATIC "${_horo_extension_form_resources}/EditorUiCustomResources.cpp")
target_compile_features(HoroEditorExtensionFormResourcesInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorExtensionFormResourcesInternal
    PUBLIC HoroEngine::ExtensionEditorForms HoroEngine::EditorTheme HoroEngine::EditorDesignSystem)

set(_horo_extension_form_resource_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/extension-form-resources")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_extension_form_resources}/EditorUiCustomResources.h"
    "${_horo_extension_form_resource_headers}/${_horo_extension_form_resources}/EditorUiCustomResources.h")
target_include_directories(HoroEditorExtensionFormResourcesInternal PUBLIC "$<BUILD_INTERFACE:${_horo_extension_form_resource_headers}>")
