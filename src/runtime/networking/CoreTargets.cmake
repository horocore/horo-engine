include("${CMAKE_CURRENT_LIST_DIR}/ApiTargets.cmake")

add_library(HoroNetworkTransportPolicy STATIC
    "${CMAKE_CURRENT_LIST_DIR}/TransportBackendComposition.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/TransportTargetComposition.cpp")
add_library(HoroEngine::NetworkTransportPolicy ALIAS HoroNetworkTransportPolicy)
target_compile_features(HoroNetworkTransportPolicy PUBLIC cxx_std_20)
target_link_libraries(HoroNetworkTransportPolicy PUBLIC HoroEngine::NetworkApi)

# Fault-injection implementations have no shipping target or installed activation surface.
if(BUILD_TESTING)
    add_library(HoroNetworkTransportNull STATIC
        ${CMAKE_CURRENT_LIST_DIR}/null/DeterministicTransport.cpp
        ${CMAKE_CURRENT_LIST_DIR}/null/NullTransportBackend.cpp)
    add_library(HoroEngine::NetworkTransportNull ALIAS HoroNetworkTransportNull)
    target_compile_features(HoroNetworkTransportNull PUBLIC cxx_std_20)
    target_link_libraries(HoroNetworkTransportNull PUBLIC HoroEngine::NetworkApi)

    add_library(HoroNetworkChaosHarness STATIC ${CMAKE_CURRENT_LIST_DIR}/null/NetworkChaosScenario.cpp)
    add_library(HoroEngine::NetworkChaosHarness ALIAS HoroNetworkChaosHarness)
    target_compile_features(HoroNetworkChaosHarness PUBLIC cxx_std_20)
    target_link_libraries(HoroNetworkChaosHarness PUBLIC HoroEngine::NetworkTransportNull)
endif()
