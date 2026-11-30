horo_add_isolated_sources(
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake)
horo_verify_isolated_links(HoroInput HoroInputPresentation HoroFoundation nlohmann_json)
horo_add_isolated_tests(cmake/HoroInputTests.cmake)
