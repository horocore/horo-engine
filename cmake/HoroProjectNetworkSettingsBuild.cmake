find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(HORO_GENERATED_DIR "${PROJECT_BINARY_DIR}/generated")
include(GenerateProjectMigrations)
include(GenerateProjectCompatibility)

horo_add_isolated_sources(
    application/project/VersionTargets.cmake
    application/project/CompatibilityTargets.cmake
    runtime/networking/ProjectPolicyTargets.cmake
    application/project/NetworkSettingsTargets.cmake)
horo_verify_isolated_links(HoroProjectNetworkSettings
    HoroProjectCompatibility HoroProjectVersion HoroFoundation HoroNetworkProjectPolicy HoroNetworkPreviewPreferences nlohmann_json)
horo_add_isolated_tests(cmake/HoroProjectCompatibilityTests.cmake)
