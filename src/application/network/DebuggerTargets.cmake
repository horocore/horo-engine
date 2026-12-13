add_library(HoroNetworkDebuggerApplication STATIC application/network/NetworkDebugger.cpp)
add_library(HoroEngine::NetworkDebuggerApplication ALIAS HoroNetworkDebuggerApplication)
target_compile_features(HoroNetworkDebuggerApplication PUBLIC cxx_std_20)
target_link_libraries(HoroNetworkDebuggerApplication PUBLIC HoroEngine::NetworkApi)

# The host adapter is intentionally absent from every non-testing inventory.
# Isolated dock tests use only the debugger projection and have no topology store.
if(BUILD_TESTING AND TARGET HoroEngine::PlayTopologyApplication)
    set(_horo_preview_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/network-preview")
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/NetworkPreviewControl.h" "${_horo_preview_headers}/NetworkPreviewControl.h")
    add_library(HoroNetworkPreviewControlInternal STATIC EXCLUDE_FROM_ALL application/network/NetworkPreviewControl.cpp)
    target_compile_features(HoroNetworkPreviewControlInternal PUBLIC cxx_std_20)
    target_include_directories(HoroNetworkPreviewControlInternal PUBLIC "${_horo_preview_headers}")
    target_link_libraries(HoroNetworkPreviewControlInternal PUBLIC HoroEngine::NetworkDebuggerApplication HoroEngine::NetworkChaosHarness HoroEngine::PlayTopologyApplication)
endif()
