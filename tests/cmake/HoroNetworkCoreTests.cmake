add_executable(HoroNetworkApiTests
        unit/runtime/networking/MessageEnvelopeTests.cpp
        unit/runtime/networking/MessageDeliveryGateTests.cpp
        unit/runtime/networking/NetworkAddressTests.cpp
        unit/runtime/networking/NetworkHandleTests.cpp
        unit/runtime/networking/NetworkFailureTests.cpp
        unit/runtime/networking/NetworkIoServiceTests.cpp
        unit/runtime/networking/NetworkLifecycleTests.cpp
        unit/runtime/networking/NetworkMetricsTests.cpp
        unit/runtime/networking/NetworkProjectSettingsTests.cpp
        unit/runtime/networking/NetworkSchemaSerializerTests.cpp
        unit/runtime/networking/NetworkTargetCapabilitiesTests.cpp
        unit/runtime/networking/PacketQueueTests.cpp
        unit/runtime/networking/ProtocolIdentityTests.cpp
        unit/runtime/networking/ReplicationDescriptorTests.cpp
        unit/runtime/networking/ReplicationMetadataCaptureTests.cpp
        unit/runtime/networking/ReplicationDeclarationPolicyTests.cpp
        unit/runtime/networking/NetworkReplicationInventoryTests.cpp
        unit/runtime/networking/ReplicationDescriptorRegistryTests.cpp
        unit/runtime/networking/ReplicationSerializerTests.cpp
        unit/runtime/networking/ReplicationRolesTests.cpp
        unit/runtime/networking/RpcDescriptorTests.cpp
        unit/runtime/networking/TransportCapabilitiesTests.cpp
        unit/runtime/networking/TransportBudgetTests.cpp
)
set(network_api_test_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/network-api")
horo_forward_build_header("${PROJECT_SOURCE_DIR}/src/runtime/networking/api/NetworkSchemaSerializers.h"
    "${network_api_test_headers}/NetworkSchemaSerializers.h")
target_include_directories(HoroNetworkApiTests PRIVATE "${network_api_test_headers}")
target_compile_features(HoroNetworkApiTests PRIVATE cxx_std_20)
target_link_libraries(HoroNetworkApiTests PRIVATE HoroEngine::NetworkApi)
target_include_directories(HoroNetworkApiTests PRIVATE $<TARGET_PROPERTY:nlohmann_json::nlohmann_json,INTERFACE_INCLUDE_DIRECTORIES>)
horo_register_catch_test(HoroNetworkApiTests LABELS "unit;network;headless")
add_executable(HoroReplicationDeclarationPublicHeaderConsumer support/ReplicationDeclarationPublicHeaderConsumer.cpp)
target_compile_features(HoroReplicationDeclarationPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroReplicationDeclarationPublicHeaderConsumer PRIVATE HoroEngine::NetworkApi)
add_test(NAME HoroReplicationDeclarationPublicHeaderConsumer COMMAND HoroReplicationDeclarationPublicHeaderConsumer)
set_tests_properties(HoroReplicationDeclarationPublicHeaderConsumer PROPERTIES LABELS "unit;network;headless;public_headers")
add_executable(HoroNetworkTransportNullTests
        support/AllocationProbe.cpp
        unit/runtime/networking/DeterministicTransportTests.cpp
        unit/runtime/networking/DeterministicTransportQualificationTests.cpp
)
target_compile_features(HoroNetworkTransportNullTests PRIVATE cxx_std_20)
target_include_directories(HoroNetworkTransportNullTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroNetworkTransportNullTests PRIVATE HoroEngine::NetworkTransportNull HoroEngine::NetworkChaosHarness)
horo_register_catch_test(HoroNetworkTransportNullTests LABELS "unit;network;headless")

add_executable(HoroNetworkTransportCompositionTests
        unit/runtime/networking/TransportBackendCompositionTests.cpp
)
target_compile_features(HoroNetworkTransportCompositionTests PRIVATE cxx_std_20)
target_link_libraries(HoroNetworkTransportCompositionTests PRIVATE HoroEngine::NetworkTransportPolicy HoroEngine::NetworkTransportNull)
horo_register_catch_test(HoroNetworkTransportCompositionTests LABELS "unit;network;headless")
add_dependencies(HoroNetworkTransportCompositionTests HoroNetworkTransportPolicyPublicHeaderConsumer HoroNetworkApiPublicHeaderConsumer)

add_executable(HoroNetworkSchemaReleaseTests unit/application/NetworkSchemaReleaseTests.cpp)
target_compile_features(HoroNetworkSchemaReleaseTests PRIVATE cxx_std_20)
target_link_libraries(HoroNetworkSchemaReleaseTests PRIVATE HoroEngine::NetworkSchemaRelease)
target_include_directories(HoroNetworkSchemaReleaseTests PRIVATE
        ${PROJECT_SOURCE_DIR}/tests/unit/runtime/networking
        $<TARGET_PROPERTY:nlohmann_json::nlohmann_json,INTERFACE_INCLUDE_DIRECTORIES>)
horo_register_catch_test(HoroNetworkSchemaReleaseTests LABELS "unit;network;release;headless")

add_executable(HoroNetworkTransportPackageTests unit/application/NetworkTransportPackageTests.cpp)
target_compile_features(HoroNetworkTransportPackageTests PRIVATE cxx_std_20)
target_link_libraries(HoroNetworkTransportPackageTests PRIVATE HoroEngine::NetworkTransportPackage
        HoroEngine::Platform nlohmann_json::nlohmann_json miniz)
target_include_directories(HoroNetworkTransportPackageTests PRIVATE
        ${PROJECT_SOURCE_DIR}/tests/unit/runtime/networking
        ${PROJECT_SOURCE_DIR}/tests/unit/packages
        ${PROJECT_SOURCE_DIR}/tests/support
        ${PROJECT_SOURCE_DIR}/tests/helpers)
add_dependencies(HoroNetworkTransportPackageTests HoroExtensionAbiFixture0 HoroExtensionAbiFixture4)
target_compile_definitions(HoroNetworkTransportPackageTests PRIVATE
        HORO_PACKAGE_NATIVE_FIXTURE="$<TARGET_FILE:HoroExtensionAbiFixture4>"
        HORO_PACKAGE_EMPTY_FIXTURE="$<TARGET_FILE:HoroExtensionAbiFixture0>")
horo_register_catch_test(HoroNetworkTransportPackageTests LABELS "unit;network;packages;headless")
