add_library(HoroEditorXRSimulatorPanelViewInternal STATIC "${CMAKE_CURRENT_LIST_DIR}/EditorXRSimulatorPanelView.cpp")
target_compile_features(HoroEditorXRSimulatorPanelViewInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorXRSimulatorPanelViewInternal
    PUBLIC HoroEditorPlayStateInternal HoroEngine::EditorXRSimulatorModel HoroEngine::EditorLocalization
    PRIVATE HoroEditorGuiContext HoroEditorXRSimulatorControlsViewInternal HoroEngine::EditorDesignSystem
        HoroEngine::Foundation HoroThirdParty::ImGui)

set(_horo_xr_simulator_panel_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-xr-simulator-panel")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/EditorXRSimulatorPanelView.h"
    "${_horo_xr_simulator_panel_headers}/editor/xr/EditorXRSimulatorPanelView.h")
target_include_directories(HoroEditorXRSimulatorPanelViewInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_xr_simulator_panel_headers}>")
horo_configure_target_header_boundary(HoroEditorXRSimulatorPanelViewInternal NO_PRIVATE_SOURCE_ROOT)
