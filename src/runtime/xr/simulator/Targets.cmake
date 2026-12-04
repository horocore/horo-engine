# Headset-free development is explicit composition above canonical XR and Input owners.
add_library(HoroXRSimulator STATIC
        runtime/xr/simulator/XRSimulatorScenario.cpp
        runtime/xr/simulator/XRSimulatorScenarioEncode.cpp
        runtime/xr/simulator/XRSimulatorScenarioDecode.cpp
        runtime/xr/simulator/XRSimulatorBindings.cpp
        runtime/xr/simulator/XRSimulatorRuntime.cpp
        runtime/xr/simulator/XRSimulatorStream.cpp
        runtime/xr/simulator/XRSimulatorCapture.cpp
)
add_library(HoroEngine::XRSimulator ALIAS HoroXRSimulator)
target_compile_features(HoroXRSimulator PUBLIC cxx_std_20)
target_link_libraries(HoroXRSimulator PUBLIC HoroEngine::XRRuntime HoroEngine::XRInputBindings
        PRIVATE HoroXRRuntimeHostInterface nlohmann_json::nlohmann_json)

set(_horo_xr_simulator_host_headers "${CMAKE_CURRENT_BINARY_DIR}/xr_simulator_host_headers")
file(MAKE_DIRECTORY "${_horo_xr_simulator_host_headers}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/runtime/xr/simulator/host/XRSimulatorHostComposition.h"
    "${_horo_xr_simulator_host_headers}/XRSimulatorHostComposition.h")
add_library(HoroXRSimulatorHostInterface INTERFACE)
target_include_directories(HoroXRSimulatorHostInterface INTERFACE "${_horo_xr_simulator_host_headers}")
target_link_libraries(HoroXRSimulatorHostInterface INTERFACE HoroEngine::XRSimulator)
target_compile_features(HoroXRSimulatorHostInterface INTERFACE cxx_std_20)
