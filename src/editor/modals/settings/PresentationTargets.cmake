add_library(HoroEditorSettingsPresentationInternal STATIC
    editor/modals/settings/SettingsModal.cpp
    editor/modals/settings/SettingsModalConfiguration.cpp
    editor/modals/settings/SettingsModalExtensions.cpp
    editor/modals/settings/SettingsModalFooter.cpp
    editor/modals/settings/SettingsModalLifecycle.cpp
    editor/modals/settings/SettingsModalCollision.cpp
    editor/modals/settings/SettingsModalCollisionCommands.cpp
    editor/modals/settings/SettingsModalCollisionDefinitions.cpp
    editor/modals/settings/SettingsModalCollisionFiltering.cpp
    editor/modals/settings/SettingsModalNavigation.cpp
    editor/modals/settings/SettingsModalMicrophoneMonitor.cpp
    editor/modals/settings/SettingsModalNavigationProject.cpp
    editor/modals/settings/SettingsModalNavigationPolicy.cpp
    editor/modals/settings/SettingsModalPrefab.cpp
    editor/modals/settings/SettingsModalUpdates.cpp
    editor/modals/settings/SettingsModalPluginDetails.cpp
    editor/modals/settings/SettingsModalPluginList.cpp
    editor/modals/settings/SettingsModalPluginShared.cpp
    editor/modals/settings/SettingsModalState.cpp
    editor/modals/extension_pages/EditorPageView.cpp)
target_compile_features(HoroEditorSettingsPresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSettingsPresentationInternal
    PUBLIC HoroEditorGuiContext HoroEngine::EditorModalHost HoroEngine::EditorSettings
        HoroEngine::EditorCollisionSettings HoroEngine::EditorNavigationProjectSettings HoroEngine::EditorPrefabProjectSettings
    PRIVATE HoroEngine::EditorDesignSystem HoroEditorGuiLiveApi HoroEditorInputActionsInternal HoroEditorMicrophoneControls
        HoroEditorUpdateSessionInternal HoroEngine::Extensions HoroEngine::ExtensionSchema HoroEngine::ExtensionMarketplace)

# The workspace Navigation document and the host's nested extension modal share these views.
set(_horo_settings_presentation_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-settings-presentation")
foreach(header IN ITEMS editor/modals/settings/NavigationSettingsDraft.h editor/modals/extension_pages/EditorPageView.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${_horo_settings_presentation_headers}/${header}")
endforeach()
target_include_directories(HoroEditorSettingsPresentationInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_settings_presentation_headers}>")
