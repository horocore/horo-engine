add_executable(HoroExtensionEditorFormsTests
    unit/extensions/EditorThemeTokenTests.cpp
    unit/extensions/EditorUiCompositionTests.cpp
    unit/extensions/EditorUiFormTests.cpp)
target_link_libraries(HoroExtensionEditorFormsTests PRIVATE HoroEngine::ExtensionEditorForms)
add_dependencies(HoroExtensionEditorFormsTests HoroExtensionEditorFormsPublicHeaderConsumer)
horo_register_catch_test(HoroExtensionEditorFormsTests LABELS "native;extensions;editor;headless")
