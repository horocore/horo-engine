add_library(HoroEditorSettingsStore STATIC
    editor/settings/EditorSettingsStore.cpp
    editor/settings/EditorSettingsStoreSerialization.cpp)
add_library(HoroEngine::EditorSettingsStore ALIAS HoroEditorSettingsStore)
target_compile_features(HoroEditorSettingsStore PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSettingsStore
    PUBLIC HoroEngine::Input HoroEngine::NetworkPreviewPreferences
    PRIVATE HoroEngine::PlatformFileStorage HoroEngine::EditorLocalization
        HoroEditorInputActionsInternal HoroFoundationJsonInternal)

add_library(HoroEditorSettings STATIC
    editor/settings/EditorConfiguration.cpp
    editor/settings/ConfigurationSettingsSession.cpp
    editor/settings/EditorSettingsService.cpp)
add_library(HoroEngine::EditorSettings ALIAS HoroEditorSettings)
target_compile_features(HoroEditorSettings PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSettings
    PUBLIC HoroEngine::EditorSettingsStore HoroEngine::Foundation
    PRIVATE HoroEngine::EditorDataBus HoroEngine::EditorLocalization
        HoroEditorInputActionsInternal HoroEditorServiceErrorsInternal)
