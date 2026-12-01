include(runtime/networking/PreviewPreferenceTargets.cmake)

add_library(HoroNetworkApi STATIC
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkDebugger.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/MessageCodecRegistry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/MessageDeliveryGate.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkAddress.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkTransportErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkFailure.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkIoService.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkLifecycle.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkMetrics.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkMetricTelemetry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkMetricTransport.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkObjectIdentity.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkProjectSettings.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkProjectSettingsSchema.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkProjectSettingsErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkTargetCapabilities.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkTargetManifest.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkTargetManifestErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/PacketBuffer.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/PacketQueue.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/ProtocolIdentityRegistry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/ReplicationDescriptor.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/ReplicationMetadataCapture.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/ReplicationDeclarationPolicy.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkReplicationInventoryCodec.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/ReplicationDescriptorRegistry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/ReplicationSerializer.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/ReplicationSerializerErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/ReplicationRoles.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/RpcDescriptor.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/RpcDescriptorErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/RpcDescriptorRegistry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/TransportCapabilities.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/TransportBackendErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/TransportBudget.cpp
)
add_library(HoroEngine::NetworkApi ALIAS HoroNetworkApi)
target_compile_features(HoroNetworkApi PUBLIC cxx_std_20)
target_link_libraries(HoroNetworkApi PUBLIC HoroEngine::Foundation HoroEngine::NetworkPreviewPreferences)
target_include_directories(HoroNetworkApi PRIVATE $<TARGET_PROPERTY:nlohmann_json::nlohmann_json,INTERFACE_INCLUDE_DIRECTORIES>)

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
