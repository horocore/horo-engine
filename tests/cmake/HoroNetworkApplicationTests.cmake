# Release verification and provider lifecycle fixtures belong to the full application graph.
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
