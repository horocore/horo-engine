include(HoroEditorSvgDependency)

horo_add_isolated_sources(
    extensions/SchemaTargets.cmake
    extensions/manifest/EditorIconTargets.cmake)
horo_verify_isolated_links(HoroExtensionEditorIcons
    HoroFoundation HoroExtensionSchema lunasvg plutovg Threads::Threads stdthreads)
horo_add_isolated_tests(cmake/HoroExtensionEditorIconsTests.cmake)
