add_library(HoroEditorXRSimulatorControlsViewInternal STATIC
    editor/xr/EditorXRSimulatorControlsView.cpp)
target_compile_features(HoroEditorXRSimulatorControlsViewInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorXRSimulatorControlsViewInternal PRIVATE
    HoroEngine::XRSimulator HoroEngine::EditorLocalization HoroThirdParty::ImGui)

set(_horo_xr_simulator_controls_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-xr-simulator-controls")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/EditorXRSimulatorControlsView.h"
    "${_horo_xr_simulator_controls_headers}/editor/xr/EditorXRSimulatorControlsView.h")
target_include_directories(HoroEditorXRSimulatorControlsViewInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_xr_simulator_controls_headers}>")
horo_configure_target_header_boundary(HoroEditorXRSimulatorControlsViewInternal)
