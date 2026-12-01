add_executable(HoroEditorSettingsStoreTests
    unit/editor/EditorSettingsStoreTests.cpp
    unit/editor/ConfigurationSettingsSessionTests.cpp)
target_compile_features(HoroEditorSettingsStoreTests PRIVATE cxx_std_20)
target_include_directories(HoroEditorSettingsStoreTests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
target_link_libraries(HoroEditorSettingsStoreTests PRIVATE
    HoroEngine::EditorSettings HoroEngine::EditorDataBus HoroEngine::EditorLocalization
    HoroEditorInputActionsInternal nlohmann_json::nlohmann_json)
add_dependencies(HoroEditorSettingsStoreTests
    HoroEditorSettingsStorePublicHeaderConsumer HoroEditorSettingsPublicHeaderConsumer
    HoroNetworkPreviewPreferencesPublicHeaderConsumer)

if(TARGET HoroEngine::RuntimeConsole)
    target_sources(HoroEditorSettingsStoreTests PRIVATE unit/editor/EditorConsoleConfigurationIntegrationTests.cpp)
    target_link_libraries(HoroEditorSettingsStoreTests PRIVATE HoroEngine::RuntimeConsole)
endif()

if(HORO_ISOLATED_BUILD_MODULE)
    horo_register_catch_test(HoroEditorSettingsStoreTests LABELS "native;editor;headless")
endif()
