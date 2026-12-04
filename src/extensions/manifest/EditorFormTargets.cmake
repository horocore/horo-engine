add_library(HoroExtensionEditorForms STATIC
    extensions/manifest/EditorUiForm.cpp
    extensions/manifest/EditorUiFormBuilder.cpp
    extensions/manifest/EditorUiComposition.cpp
    extensions/manifest/EditorUiPlot.cpp
    extensions/manifest/EditorUiFormRender.cpp
    extensions/host/EditorThemeTokensValidation.cpp
    extensions/host/EditorThemeTokensColor.cpp
    extensions/host/EditorThemeTokensLayout.cpp
    extensions/host/EditorThemeTokensBehavior.cpp)
add_library(HoroEngine::ExtensionEditorForms ALIAS HoroExtensionEditorForms)
target_compile_features(HoroExtensionEditorForms PUBLIC cxx_std_20)
target_link_libraries(HoroExtensionEditorForms
    PUBLIC HoroEngine::Foundation
    PRIVATE HoroEngine::ExtensionSchema)
