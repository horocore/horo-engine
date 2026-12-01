horo_add_isolated_sources(
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    editor/input/Targets.cmake)
horo_verify_isolated_links(HoroInput HoroInputPresentation HoroFoundationCore nlohmann_json)
horo_verify_isolated_links(HoroEditorInputActionsInternal HoroInput HoroInputPresentation HoroFoundationCore nlohmann_json)
horo_add_isolated_tests(cmake/HoroInputTests.cmake)
