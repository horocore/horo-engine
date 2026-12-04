add_executable(HoroXRSimulatorTests
        support/AllocationProbe.cpp
        unit/runtime/xr/XRSimulatorScenarioTests.cpp
        unit/runtime/xr/XRSimulatorRuntimeTests.cpp
        unit/runtime/xr/XRSimulatorCaptureTests.cpp
        unit/runtime/xr/XRSimulatorBindingTests.cpp
)
target_compile_features(HoroXRSimulatorTests PRIVATE cxx_std_20)
target_include_directories(HoroXRSimulatorTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroXRSimulatorTests PRIVATE HoroEngine::XRSimulator HoroXRSimulatorHostInterface)
horo_register_catch_test(HoroXRSimulatorTests LABELS "unit;xr;headless;simulator;lifecycle")

target_sources(HoroXRSimulatorPublicHeaderConsumer PRIVATE public_headers/XRSimulatorConsumer.cpp)

add_library(HoroXRSimulatorHostConsumer OBJECT public_headers/XRSimulatorHostConsumer.cpp)
target_compile_features(HoroXRSimulatorHostConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroXRSimulatorHostConsumer PRIVATE HoroXRSimulatorHostInterface)
add_dependencies(HoroXRSimulatorTests HoroXRSimulatorPublicHeaderConsumer HoroXRSimulatorHostConsumer)

if(TARGET HoroEditorXRSimulatorControlsViewInternal)
    add_executable(HoroEditorXRSimulatorControlsTests unit/editor/EditorXRSimulatorControlsTests.cpp)
    target_link_libraries(HoroEditorXRSimulatorControlsTests PRIVATE HoroEditorXRSimulatorControlsViewInternal
        HoroEngine::XRSimulator HoroEngine::EditorLocalization HoroThirdParty::ImGui)
    horo_register_catch_test(HoroEditorXRSimulatorControlsTests LABELS "native;headless;editor;xr;simulator")
endif()

if(TARGET HoroEditorXRSimulatorPanelViewInternal)
    add_executable(HoroEditorXRSimulatorPanelTests unit/editor/EditorXRSimulatorPanelTests.cpp)
    target_link_libraries(HoroEditorXRSimulatorPanelTests PRIVATE HoroEditorXRSimulatorPanelViewInternal
        HoroEditorGuiContext HoroEngine::EditorDataBus HoroEngine::EditorLocalization HoroEngine::EditorSettings
        HoroEngine::EditorTheme HoroEngine::Foundation HoroEngine::Input HoroThirdParty::ImGui)
    horo_register_catch_test(HoroEditorXRSimulatorPanelTests LINUX_FOCUSED LINUX_ISOLATED_PROFILE editor-xr-simulator
        LABELS "native;headless;editor;xr;simulator")
endif()
