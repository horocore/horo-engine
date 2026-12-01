target_sources(HoroExtensionsPublicHeaderConsumer PRIVATE support/EditorActivityPublicContract.cpp support/EditorPagePublicContract.cpp support/EditorInspectorPublicContract.cpp)

add_library(HoroNativeServiceFailureFixture MODULE fixtures/extensions/NativeServiceFailureModule.c)
set_target_properties(HoroNativeServiceFailureFixture PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES C_EXTENSIONS OFF)
target_link_libraries(HoroNativeServiceFailureFixture PRIVATE HoroEngine::Extensions)
foreach(role IN ITEMS Provider Client)
    add_library(HoroNativeService${role}Fixture MODULE fixtures/extensions/NativeServiceConcurrentModule.c)
    set_target_properties(HoroNativeService${role}Fixture PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES C_EXTENSIONS OFF)
    target_link_libraries(HoroNativeService${role}Fixture PRIVATE HoroEngine::Extensions)
endforeach()
target_compile_definitions(HoroNativeServiceProviderFixture PRIVATE HORO_REFERENCE_CLIENT=0)
target_compile_definitions(HoroNativeServiceClientFixture PRIVATE HORO_REFERENCE_CLIENT=1)

add_executable(HoroNativeExtensionServiceTests
    unit/extensions/ExtensionServiceAbiTests.cpp
    unit/extensions/NativeExtensionServiceShapeTests.cpp
    unit/extensions/NativeExtensionServiceLifetimeTests.cpp
    unit/extensions/NativeExtensionServiceShutdownTests.cpp)
target_compile_features(HoroNativeExtensionServiceTests PRIVATE cxx_std_20)
# Expose only the native service test contracts to this target.
set(native_service_test_include "${CMAKE_CURRENT_BINARY_DIR}/native-service-private")
file(MAKE_DIRECTORY "${native_service_test_include}/extensions/host")
horo_forward_build_header("${PROJECT_SOURCE_DIR}/src/extensions/host/NativeExtensionServiceInternal.h"
    "${native_service_test_include}/extensions/host/NativeExtensionServiceInternal.h")
horo_forward_build_header("${PROJECT_SOURCE_DIR}/src/extensions/host/ExtensionAbiValidation.h"
    "${native_service_test_include}/extensions/host/ExtensionAbiValidation.h")
target_include_directories(HoroNativeExtensionServiceTests PRIVATE "${native_service_test_include}" "${PROJECT_SOURCE_DIR}/tests/support")
target_link_libraries(HoroNativeExtensionServiceTests
    PRIVATE HoroEngine::Extensions HoroEngine::PlatformProcess Catch2::Catch2WithMain)
target_compile_definitions(HoroNativeExtensionServiceTests PRIVATE
    HORO_NATIVE_SERVICE_FAILURE_FIXTURE="$<TARGET_FILE:HoroNativeServiceFailureFixture>"
    HORO_NATIVE_SERVICE_PROVIDER_FIXTURE="$<TARGET_FILE:HoroNativeServiceProviderFixture>"
    HORO_NATIVE_SERVICE_CLIENT_FIXTURE="$<TARGET_FILE:HoroNativeServiceClientFixture>")
add_dependencies(HoroNativeExtensionServiceTests HoroNativeServiceFailureFixture HoroNativeServiceProviderFixture
    HoroNativeServiceClientFixture HoroExtensionsPublicHeaderConsumer)
set(native_service_retention_case "Loaded service headless destruction on worker retains owner-only native finalization for restart")
add_test(NAME HoroNativeExtensionServiceTests COMMAND HoroNativeExtensionServiceTests "~${native_service_retention_case}")
add_test(NAME HoroNativeExtensionServiceOffLaneRetentionTests COMMAND HoroNativeExtensionServiceTests "${native_service_retention_case}")
set_tests_properties(HoroNativeExtensionServiceTests HoroNativeExtensionServiceOffLaneRetentionTests
    PROPERTIES TIMEOUT 60 LABELS "extensions;sdk;native;ci-windows")
