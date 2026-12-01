horo_add_isolated_sources(
    extensions/SchemaTargets.cmake
    extensions/manifest/EditorFormTargets.cmake)
horo_verify_isolated_links(HoroExtensionEditorForms HoroExtensionSchema HoroFoundation)
horo_add_isolated_tests(cmake/HoroExtensionEditorFormsTests.cmake)
