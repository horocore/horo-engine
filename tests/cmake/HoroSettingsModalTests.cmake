add_executable(HoroSettingsModalLifecycleTests unit/editor/SettingsModalLifecycleTests.cpp)
target_include_directories(HoroSettingsModalLifecycleTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroSettingsModalLifecycleTests PRIVATE
    HoroEditorSettingsPresentationInternal HoroEngine::EditorTheme HoroEngine::EditorNativeAssetRegistrySource
    HoroEngine::ProjectMutationGuard HoroEngine::SceneSource)
horo_register_catch_test(HoroSettingsModalLifecycleTests LABELS "unit;editor;settings;headless")

add_executable(HoroSettingsModalPresentationTests
    unit/editor/CollisionSettingsPresentationTests.cpp
    unit/editor/NavigationDefinitionPresentationTests.cpp
    unit/editor/NavigationPolicyPresentationTests.cpp
    unit/editor/PrefabSettingsPresentationTests.cpp
    unit/editor/ProjectConfigurationPresentationTests.cpp
    unit/editor/SettingsModalPresentationTests.cpp)
set(settings_internal_header "editor/modals/settings/SettingsModalInternal.h")
set(settings_test_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/settings-test-headers")
horo_forward_build_header("${PROJECT_SOURCE_DIR}/src/${settings_internal_header}"
    "${settings_test_headers}/${settings_internal_header}")
target_include_directories(HoroSettingsModalPresentationTests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/src/editor/modals/settings" "${settings_test_headers}")
target_link_libraries(HoroSettingsModalPresentationTests PRIVATE
    HoroEditorSettingsPresentationInternal HoroEngine::EditorTheme HoroEditorMicrophoneControls HoroEditorUpdateSessionInternal
    HoroEngine::EditorNativeAssetRegistrySource HoroEngine::Extensions HoroEngine::GameplayAccessibility
    HoroEngine::Prefab HoroEngine::ProjectMutationGuard HoroEngine::SceneSource HoroEngine::PlatformServicesAuthoring)
add_dependencies(HoroSettingsModalPresentationTests HoroEditorSettingsPresentationInternalPublicHeaderConsumer)
horo_register_catch_test(HoroSettingsModalPresentationTests LABELS "unit;editor;settings;headless")

foreach(target IN ITEMS HoroSettingsModalLifecycleTests HoroSettingsModalPresentationTests)
    horo_collect_linked_targets(settings_test_dependencies "${target}")
    foreach(dependency IN ITEMS HoroGui HoroEditorServices HoroRenderOpenGL HoroRenderMetal HoroRenderVulkan HoroRenderD3D12)
        if(dependency IN_LIST settings_test_dependencies)
            message(FATAL_ERROR "${target} reaches GUI composition or a renderer backend via ${dependency}")
        endif()
    endforeach()
endforeach()
