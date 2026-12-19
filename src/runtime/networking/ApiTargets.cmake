include("${CMAKE_CURRENT_LIST_DIR}/ProjectPolicyTargets.cmake")

add_library(HoroNetworkApi STATIC
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkDebugger.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/MessageCodecRegistry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/MessageDeliveryGate.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkTransportErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkFailure.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkIoService.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkDiagnosticCapture.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkTrace.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkLifecycle.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkMetrics.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkMetricTelemetry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkMetricTransport.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkObjectIdentity.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkSchemaManifest.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkSchemaSerializers.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkServiceDiscovery.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkTargetCapabilities.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkTargetManifest.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/NetworkTargetManifestErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/PacketBuffer.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/PacketQueue.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/ProtocolIdentityRegistry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/ReplicationMetadataCapture.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/ReplicationSerializer.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/ReplicationSerializerErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/ReplicationRoles.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/RpcDescriptor.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/RpcDescriptorErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/RpcDescriptorRegistry.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/TransportBackendErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/TransportBudget.cpp
)
add_library(HoroEngine::NetworkApi ALIAS HoroNetworkApi)
target_compile_features(HoroNetworkApi PUBLIC cxx_std_20)
target_link_libraries(HoroNetworkApi PUBLIC HoroEngine::Foundation HoroEngine::NetworkProjectPolicy)
target_include_directories(HoroNetworkApi PRIVATE $<TARGET_PROPERTY:nlohmann_json::nlohmann_json,INTERFACE_INCLUDE_DIRECTORIES>)
