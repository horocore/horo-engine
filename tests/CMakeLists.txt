add_test(NAME HoroSaveJunitOutputPathTest
    COMMAND "${CMAKE_COMMAND}" "-DHORO_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/save-junit-output-path" "-DHORO_TEST_CONFIG=$<CONFIG>"
    -P "${PROJECT_SOURCE_DIR}/tests/cmake/RunSaveJunitOutputPathTest.cmake")
set_tests_properties(HoroSaveJunitOutputPathTest PROPERTIES LABELS "unit;save;cmake;ci-windows" TIMEOUT 90)

add_test(NAME HoroSaveObservabilityDependencyPolicyTest
    COMMAND "${CMAKE_COMMAND}" "-DHORO_ENGINE_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
    "-DHORO_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/save-observability-dependency"
    -P "${PROJECT_SOURCE_DIR}/tests/cmake/RunSaveObservabilityDependencyPolicyTest.cmake")
set_tests_properties(HoroSaveObservabilityDependencyPolicyTest PROPERTIES LABELS "unit;save;architecture")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/HoroProtobufCoverageTests.cmake")
include(Catch)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/HoroCiSuites.cmake")

# A portable lease consumer must link without the native Platform archive or its ordering.
add_executable(HoroPublicationLockFoundationConsumer support/PublicationLockFoundationConsumer.cpp)
target_compile_features(HoroPublicationLockFoundationConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPublicationLockFoundationConsumer PRIVATE HoroEngine::Foundation)
add_test(NAME HoroPublicationLockFoundationConsumer COMMAND HoroPublicationLockFoundationConsumer)
set_tests_properties(HoroPublicationLockFoundationConsumer PROPERTIES LABELS "unit;foundation;headless;ci-windows;sonar-coverage")

add_test(NAME HoroDependencyDirectionNegativeConfigureTest
    COMMAND "${CMAKE_COMMAND}"
        "-DHORO_ENGINE_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DHORO_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/dependency-direction-negative"
        -P "${PROJECT_SOURCE_DIR}/tests/cmake/RunDependencyDirectionNegativeTest.cmake")
set_tests_properties(HoroDependencyDirectionNegativeConfigureTest PROPERTIES
    LABELS "architecture;cmake")

add_test(NAME HoroAudioDependencyPolicyTest
    COMMAND "${CMAKE_COMMAND}"
        "-DHORO_ENGINE_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        -P "${PROJECT_SOURCE_DIR}/tests/cmake/VerifyAudioDependencyPolicy.cmake")
set_tests_properties(HoroAudioDependencyPolicyTest PROPERTIES
    LABELS "architecture;cmake;audio")

add_test(NAME HoroAudioCallbackLockPolicyTest
    COMMAND "${CMAKE_COMMAND}"
        "-DHORO_ENGINE_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        -P "${PROJECT_SOURCE_DIR}/tests/cmake/VerifyAudioCallbackLockPolicy.cmake")
set_tests_properties(HoroAudioCallbackLockPolicyTest PROPERTIES
    LABELS "architecture;cmake;audio;realtime-safety")

add_test(NAME HoroMcpBoundaryNegativeConfigureTest
    COMMAND "${CMAKE_COMMAND}"
        "-DHORO_ENGINE_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DHORO_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/mcp-boundary-negative"
        -P "${PROJECT_SOURCE_DIR}/tests/cmake/RunMcpBoundaryNegativeTest.cmake")
set_tests_properties(HoroMcpBoundaryNegativeConfigureTest PROPERTIES
    LABELS "architecture;cmake;mcp")

add_test(NAME HoroGameplayManifestRevisionValidationTest
    COMMAND "${CMAKE_COMMAND}"
        "-DHORO_ENGINE_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DHORO_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/gameplay-manifest-validation"
        -P "${PROJECT_SOURCE_DIR}/tests/cmake/RunGameplayManifestRevisionValidationTest.cmake")
set_tests_properties(HoroGameplayManifestRevisionValidationTest PROPERTIES
    LABELS "gameplay;cmake")

add_test(NAME HoroGameplayModuleInputManifestTest
    COMMAND "${CMAKE_COMMAND}"
        "-DHORO_ENGINE_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DHORO_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/gameplay-input-manifest"
        "-DPYTHON_EXECUTABLE=${Python3_EXECUTABLE}"
        "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "-DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}"
        "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
        -P "${PROJECT_SOURCE_DIR}/tests/cmake/RunGameplayModuleInputManifestTest.cmake")
set_tests_properties(HoroGameplayModuleInputManifestTest PROPERTIES
    LABELS "gameplay;cmake;ci-windows" TIMEOUT 90)

add_test(NAME HoroExtensionSdkExternalConsumerTest
    COMMAND "${CMAKE_COMMAND}"
        "-DHORO_EXTENSION_SDK_PACKAGE_DIR=${HORO_EXTENSION_SDK_PACKAGE_DIR}"
        "-DHORO_EXTENSION_SDK_VERSION=${HORO_EXTENSION_SDK_VERSION}"
        "-DHORO_ENGINE_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DHORO_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/extension-sdk-consumer"
        "-DCMAKE_GENERATOR=${CMAKE_GENERATOR}"
        "-DCMAKE_GENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
        "-DCMAKE_GENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
        "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}"
        "-DCMAKE_LINKER=${CMAKE_LINKER}"
        "-DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}"
        "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
        -P "${PROJECT_SOURCE_DIR}/tests/cmake/RunExtensionSdkConsumerTest.cmake")
set_tests_properties(HoroExtensionSdkExternalConsumerTest PROPERTIES
    LABELS "extensions;sdk;cmake")

add_test(NAME HoroExtensionSdkReconfigureTest
    COMMAND "${CMAKE_COMMAND}"
        "-DHORO_ENGINE_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DHORO_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/extension-sdk-reconfigure"
        "-DCMAKE_GENERATOR=${CMAKE_GENERATOR}"
        "-DCMAKE_GENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
        "-DCMAKE_GENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
        -P "${PROJECT_SOURCE_DIR}/tests/cmake/RunExtensionSdkReconfigureTest.cmake")
set_tests_properties(HoroExtensionSdkReconfigureTest PROPERTIES
    LABELS "extensions;sdk;cmake")

add_test(NAME HoroExtensionScaffoldsTest
    COMMAND "${CMAKE_COMMAND}"
        "-DHORO_EXTENSION_SDK_PACKAGE_DIR=${HORO_EXTENSION_SDK_PACKAGE_DIR}"
        "-DHORO_EXTENSION_SCAFFOLDER=${HORO_EXTENSION_SDK_PACKAGE_DIR}/bin/project.py"
        "-DHORO_EXTENSION_ACTIVATION_TEST=$<TARGET_FILE:HoroPackagedExtensionActivation>"
        "-DHORO_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/extension-scaffolds"
        "-DPYTHON_EXECUTABLE=${Python3_EXECUTABLE}"
        "-DCMAKE_GENERATOR=${CMAKE_GENERATOR}"
        "-DCMAKE_GENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
        "-DCMAKE_GENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
        -P "${PROJECT_SOURCE_DIR}/tests/cmake/RunExtensionScaffoldsTest.cmake")
set_tests_properties(HoroExtensionScaffoldsTest PROPERTIES
    LABELS "extensions;sdk;cmake")

add_test(NAME HoroExtensionAuthorCiTest
    COMMAND "${CMAKE_COMMAND}"
        "-DHORO_EXTENSION_SDK_PACKAGE_DIR=${HORO_EXTENSION_SDK_PACKAGE_DIR}"
        "-DPYTHON_EXECUTABLE=${Python3_EXECUTABLE}"
        "-DHORO_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/extension-author-ci"
        -P "${PROJECT_SOURCE_DIR}/tests/cmake/RunExtensionAuthorCiTest.cmake")
set_tests_properties(HoroExtensionAuthorCiTest PROPERTIES LABELS "extensions;sdk;cmake")

# One translation unit per registered public header verifies that consumers can
# compile the contract using only its owning target's usage requirements.
horo_add_public_header_consumer_targets()
target_sources(HoroSecurityPublicHeaderConsumer PRIVATE support/ConfigurationCredentialPublicContract.cpp)
target_sources(HoroPlatformServicesExtensionPublicHeaderConsumer PRIVATE
        support/PlatformHostServicesPublicContract.cpp
        support/PlatformHostServicesReversePublicContract.cpp)
target_sources(HoroPlatformServicesPublicHeaderConsumer PRIVATE support/PlatformOfflinePublicContract.cpp)
target_sources(HoroWorldBakeApplicationPublicHeaderConsumer PRIVATE support/WorldBakePublicContract.cpp)
target_sources(HoroPlatformServicesPublicHeaderConsumer PRIVATE support/CloudProviderPublicContract.cpp)
target_sources(HoroAIPublicHeaderConsumer PRIVATE support/AIDecisionReloadPublicContract.cpp)
target_sources(HoroAISceneIntegrationPublicHeaderConsumer PRIVATE support/AIDecisionReservationPublicContract.cpp)
target_sources(HoroAssetsPublicHeaderConsumer PRIVATE support/AssetSelectedCapturePublicContract.cpp
        support/AssetReimportDestinationPublicContract.cpp)
target_sources(HoroEditorModelPublicHeaderConsumer PRIVATE support/PartitionedWorldPublicContract.cpp support/NavigationInspectorPublicContract.cpp support/PhysicsInspectorPublicContract.cpp)
target_sources(HoroPrefabAuthoringPublicHeaderConsumer PRIVATE support/PrefabValueOverridePublicContract.cpp)
target_sources(HoroPCGPublicHeaderConsumer PRIVATE support/PCGNodeCatalogPublicHeaderConsumer.cpp)
target_sources(HoroShaderBuildPublicHeaderConsumer PRIVATE support/ShaderBuildPublicHeaderConsumer.cpp)
target_sources(HoroShaderHotReloadPublicHeaderConsumer PRIVATE support/ShaderHotReloadPublicHeaderConsumer.cpp)
target_sources(HoroVfxApiPublicHeaderConsumer PRIVATE support/VfxWorldPublicHeaderConsumer.cpp)
target_sources(HoroVfxApiPublicHeaderConsumer PRIVATE support/VfxGpuReadbackPublicHeaderConsumer.cpp)
target_sources(HoroRenderApiPublicHeaderConsumer PRIVATE support/RenderGraphWorkloadPublicHeaderConsumer.cpp)
target_sources(HoroRenderApiPublicHeaderConsumer PRIVATE support/VfxDrawPublicHeaderConsumer.cpp)
target_sources(HoroRenderApiPublicHeaderConsumer PRIVATE support/ShaderArtifactPublicHeaderConsumer.cpp)
target_sources(HoroRenderApiPublicHeaderConsumer PRIVATE support/RenderGraphInspectionPublicHeaderConsumer.cpp)
target_sources(HoroRenderFrontendPublicHeaderConsumer PRIVATE support/RenderFrontendInspectionPublicHeaderConsumer.cpp)
target_sources(HoroRenderFrontendPublicHeaderConsumer PRIVATE support/LightFramePoolPublicHeaderConsumer.cpp)
target_sources(HoroRenderFrontendPublicHeaderConsumer PRIVATE support/VfxFramePublicHeaderConsumer.cpp)
if(TARGET HoroGuiPublicHeaderConsumer)
    target_sources(HoroGuiPublicHeaderConsumer PRIVATE support/EditorWrappedTextPublicHeaderConsumer.cpp)
endif()
target_sources(HoroRenderApiPublicHeaderConsumer PRIVATE support/PostProcessPublicHeaderConsumer.cpp)
target_sources(HoroRenderFrontendPublicHeaderConsumer PRIVATE support/RenderGraphFramePublicHeaderConsumer.cpp)
target_sources(HoroRenderApiPublicHeaderConsumer PRIVATE support/RenderParallelWorkPublicHeaderConsumer.cpp)
target_sources(HoroRenderFrontendPublicHeaderConsumer PRIVATE support/RenderParallelFrontendPublicHeaderConsumer.cpp)
target_sources(HoroRuntimeUiPublicHeaderConsumer PRIVATE support/RuntimeUiUnicodePublicContract.cpp)
target_sources(HoroRuntimeUiPublicHeaderConsumer PRIVATE support/RuntimeUiInspectionPublicContract.cpp)
target_sources(HoroInputPublicHeaderConsumer PRIVATE support/InputCollectionPublicContract.cpp)
target_sources(HoroInputPublicHeaderConsumer PRIVATE support/InputRebindingPublicContract.cpp)
target_sources(HoroPackagesPublicHeaderConsumer PRIVATE support/PackageCachePublicContract.cpp support/PackageMigrationPublicContract.cpp)
target_sources(HoroSecurityEnvelopePublicHeaderConsumer PRIVATE support/SecurityEnvelopePublicContract.cpp)
add_test(NAME HoroSecurityEnvelopeSdkContract COMMAND "${CMAKE_COMMAND}"
    "-DSDK_DIR=${HORO_GAMEPLAY_SDK_PACKAGE_DIR}"
    "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/security-envelope-sdk-contract"
    "-DCONSUMER_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}/support/SecurityEnvelopePublicContract.cpp"
    "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}" "-DBUILD_CONFIG=$<CONFIG>" "-DGENERATOR=${CMAKE_GENERATOR}"
    "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}" "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
    "-DCMAKE_CXX_COMPILER_LAUNCHER=${CMAKE_CXX_COMPILER_LAUNCHER}"
    "-DCMAKE_CXX_FLAGS=${CMAKE_CXX_FLAGS}" "-DCMAKE_CXX_FLAGS_DEBUG=${CMAKE_CXX_FLAGS_DEBUG}"
    "-DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}" "-DCMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}"
    "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RunSecurityEnvelopeSdkContract.cmake")
set_tests_properties(HoroSecurityEnvelopeSdkContract PROPERTIES LABELS "architecture;security;sdk;headless" TIMEOUT 90)

target_sources(HoroCharacterInputPublicHeaderConsumer PRIVATE support/DesiredMotionPublicContract.cpp)
target_sources(HoroGameplayApiPublicHeaderConsumer PRIVATE support/PersistenceInstallationPublicHeaderConsumer.cpp)
target_sources(HoroRuntimePublicHeaderConsumer PRIVATE support/SaveSceneCanonicalPublicHeaderConsumer.cpp)
target_sources(HoroRuntimeScenePublicHeaderConsumer PRIVATE support/SaveContentWorldPublicHeaderConsumer.cpp)
target_sources(HoroWorldStreamingPublicHeaderConsumer PRIVATE support/StreamingOwnerFramePublicContract.cpp support/StreamingEvictionPublicContract.cpp)

execute_process(
        COMMAND "${Python3_EXECUTABLE}" -c "import pytest; print(pytest.__version__)"
        RESULT_VARIABLE HORO_PYTEST_IMPORT_RESULT
        OUTPUT_VARIABLE HORO_PYTEST_VERSION
        ERROR_VARIABLE HORO_PYTEST_IMPORT_ERROR
        OUTPUT_STRIP_TRAILING_WHITESPACE
)
if (NOT HORO_PYTEST_IMPORT_RESULT EQUAL 0)
    message(WARNING
            "BUILD_TESTING: pytest is not available; skipping repository Python tests."
    )
else ()
    message(STATUS "Using pytest ${HORO_PYTEST_VERSION} with ${Python3_EXECUTABLE}")

    add_test(NAME HoroPythonToolingTests
            COMMAND "${Python3_EXECUTABLE}" -m pytest
            "${PROJECT_SOURCE_DIR}/tests/python"
            --quiet
            --basetemp "${CMAKE_CURRENT_BINARY_DIR}/pytest-temp"
    )
    set_tests_properties(HoroPythonToolingTests PROPERTIES
            LABELS "python;tooling"
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
            ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1;PYTHONUTF8=1"
    )
endif ()

add_compile_definitions(HORO_PROJECT_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

function(horo_register_catch_test target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "LABELS;EXTRA_ARGS;PROPERTIES;TEST_SPEC")
    set(test_specification)
    if(ARG_TEST_SPEC)
        list(APPEND test_specification TEST_SPEC ${ARG_TEST_SPEC})
    endif()
    horo_ci_catch_labels(${target})
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_definitions(${target} PRIVATE HORO_PROJECT_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    target_link_libraries(${target} PRIVATE Catch2::Catch2WithMain)
    catch_discover_tests(${target}
            TEST_PREFIX "${target}::"
            ${test_specification}
            EXTRA_ARGS ${ARG_EXTRA_ARGS}
    )
    horo_ci_catch_properties(${target})
endfunction()

add_executable(HoroCaptionTransportContractConsumer support/CaptionTransportPublicHeaderConsumer.cpp)
target_link_libraries(HoroCaptionTransportContractConsumer PRIVATE HoroEngine::CaptionTransport)
add_test(NAME HoroCaptionTransportContractConsumer COMMAND HoroCaptionTransportContractConsumer)
set_tests_properties(HoroCaptionTransportContractConsumer PROPERTIES LABELS "unit;accessibility;headless;public_headers")
add_executable(HoroPlatformAccessibilityContractConsumer support/PlatformAccessibilityPublicHeaderConsumer.cpp)
target_link_libraries(HoroPlatformAccessibilityContractConsumer PRIVATE HoroEngine::PlatformAccessibility)
add_test(NAME HoroPlatformAccessibilityContractConsumer COMMAND HoroPlatformAccessibilityContractConsumer)
set_tests_properties(HoroPlatformAccessibilityContractConsumer PROPERTIES LABELS "unit;accessibility;headless;public_headers")
add_executable(HoroGameplayAccessibilityTests unit/gameplay/GameplayAccessibilityTests.cpp support/AllocationProbe.cpp)
target_include_directories(HoroGameplayAccessibilityTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroGameplayAccessibilityTests PRIVATE HoroEngine::GameplayAccessibility)
horo_register_catch_test(HoroGameplayAccessibilityTests LABELS "unit;gameplay;accessibility;headless")
add_executable(HoroGameplayAccessibilityContractConsumer support/GameplayAccessibilityPublicHeaderConsumer.cpp)
target_link_libraries(HoroGameplayAccessibilityContractConsumer PRIVATE HoroEngine::GameplayAccessibility)
add_test(NAME HoroGameplayAccessibilityContractConsumer COMMAND HoroGameplayAccessibilityContractConsumer)
set_tests_properties(HoroGameplayAccessibilityContractConsumer PROPERTIES LABELS "unit;gameplay;accessibility;headless;public_headers")
add_executable(HoroInputAccessibilityTests unit/runtime/InputAccessibilityTests.cpp
        unit/runtime/InputGyroscopeTests.cpp
        unit/runtime/InputAccessibilityRouterTests.cpp support/AllocationProbe.cpp)
target_include_directories(HoroInputAccessibilityTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroInputAccessibilityTests PRIVATE HoroEngine::Input nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroInputAccessibilityTests LABELS "unit;input;accessibility;headless")
add_executable(HoroInputAccessibilityPublicHeaderConsumer support/InputAccessibilityPublicHeaderConsumer.cpp)
target_link_libraries(HoroInputAccessibilityPublicHeaderConsumer PRIVATE HoroEngine::Input)
add_test(NAME HoroInputAccessibilityPublicHeaderConsumer COMMAND HoroInputAccessibilityPublicHeaderConsumer)
set_tests_properties(HoroInputAccessibilityPublicHeaderConsumer PROPERTIES LABELS "unit;input;accessibility;headless;public_headers")
add_executable(HoroVisualAccessibilityTests
        unit/runtime/VisualAccessibilityTests.cpp
        unit/runtime/VisualSafetyTests.cpp
        unit/runtime/ContrastTests.cpp
)
target_link_libraries(HoroVisualAccessibilityTests PRIVATE HoroEngine::VisualAccessibility)
horo_register_catch_test(HoroVisualAccessibilityTests LABELS "unit;accessibility;headless")
add_executable(HoroVisualAccessibilityContractConsumer support/VisualAccessibilityPublicHeaderConsumer.cpp)
target_link_libraries(HoroVisualAccessibilityContractConsumer PRIVATE HoroEngine::VisualAccessibility)
add_test(NAME HoroVisualAccessibilityContractConsumer COMMAND HoroVisualAccessibilityContractConsumer)
set_tests_properties(HoroVisualAccessibilityContractConsumer PROPERTIES LABELS "unit;accessibility;headless;public_headers;ci-windows")
add_executable(HoroContrastContractConsumer support/ContrastContractConsumer.cpp)
target_link_libraries(HoroContrastContractConsumer PRIVATE HoroEngine::VisualAccessibility)
add_test(NAME HoroContrastContractConsumer COMMAND HoroContrastContractConsumer)
set_tests_properties(HoroContrastContractConsumer PROPERTIES LABELS "unit;accessibility;headless;public_headers;ci-windows")
add_executable(HoroRuntimeConsoleTests
    unit/runtime/console/CommandRegistryTests.cpp
    unit/runtime/console/CommandExecutorTests.cpp
    unit/runtime/console/ConsoleVariableTests.cpp
    unit/runtime/console/ConsoleVariableSetTests.cpp
    unit/runtime/console/ConsoleBuiltinsTests.cpp
    unit/runtime/console/ConsolePresentationTests.cpp
    unit/runtime/console/ConsoleHistoryProjectionTests.cpp
    unit/runtime/console/ConsoleLogProjectionTests.cpp
    unit/runtime/console/ConsoleOperationProjectionTests.cpp
    unit/runtime/console/OverlayLayoutTests.cpp
    unit/runtime/console/ConsolePrivacyTests.cpp
    unit/runtime/console/ConsoleStartupTests.cpp
    unit/runtime/console/ConsoleStartupExecutionTests.cpp
    unit/runtime/console/EditorConsoleLaunchTests.cpp
    unit/runtime/console/ConsoleSceneOverlayTests.cpp
    unit/runtime/console/NetworkConsoleInspectionTests.cpp
    unit/runtime/console/ConsoleConfigurationTests.cpp)
target_link_libraries(HoroRuntimeConsoleTests PRIVATE HoroEngine::RuntimeConsole HoroEngine::RuntimeConsoleStartup HoroEngine::RuntimeConsoleUi HoroEditorConsoleLaunchInternal HoroEngine::RuntimeScene HoroRuntimeConsoleSceneInternal HoroNetworkConsoleInspectionInternal)
horo_register_catch_test(HoroRuntimeConsoleTests)
add_executable(HoroRuntimeConsoleProductTests
    unit/runtime/console/ConsoleProductTests.cpp
    unit/runtime/console/ConsoleTelemetryBindingsTests.cpp
    unit/runtime/console/ConsoleSupportBindingsTests.cpp)
target_link_libraries(HoroRuntimeConsoleProductTests PRIVATE HoroEngine::RuntimeConsoleDefaults)
horo_register_catch_test(HoroRuntimeConsoleProductTests)
add_executable(HoroRuntimeConsoleArtifact support/RuntimeConsoleArtifact.cpp)
target_compile_features(HoroRuntimeConsoleArtifact PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeConsoleArtifact PRIVATE HoroEngine::RuntimeConsoleDefaults)
add_dependencies(HoroRuntimeConsoleProductTests HoroRuntimeConsoleArtifact)
add_test(NAME HoroRuntimeConsoleArtifactContract COMMAND "${CMAKE_COMMAND}"
    "-Dpython=${Python3_EXECUTABLE}"
    "-Dverifier=${PROJECT_SOURCE_DIR}/scripts/qualify_console_artifact.py"
    "-Dprofile=${HORO_RUNTIME_CONSOLE_PROFILE}"
    "-Dbinary=$<TARGET_FILE:HoroRuntimeConsoleArtifact>"
    "-Darchive=$<TARGET_FILE:HoroRuntimeConsoleDefaults>"
    "-Dreport=${CMAKE_CURRENT_BINARY_DIR}/runtime-console-artifact-${HORO_RUNTIME_CONSOLE_PROFILE}-$<CONFIG>.json"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RunRuntimeConsoleArtifactContract.cmake")
set_tests_properties(HoroRuntimeConsoleArtifactContract PROPERTIES
    LABELS "runtime;console;profile;binary;headless;ci-windows" RUN_SERIAL TRUE TIMEOUT 60)
if(HORO_RUNTIME_CONSOLE_PROFILE STREQUAL "Editor" OR HORO_RUNTIME_CONSOLE_PROFILE STREQUAL "Development")
    add_executable(HoroRuntimeConsoleSceneTests unit/runtime/console/ConsoleSceneBindingsTests.cpp)
    target_link_libraries(HoroRuntimeConsoleSceneTests PRIVATE HoroEngine::RuntimeConsoleScene HoroEngine::RuntimeConsoleDefaults HoroEngine::RuntimeScene)
    horo_register_catch_test(HoroRuntimeConsoleSceneTests)
endif()
add_test(NAME HoroRuntimeConsoleSdkContract COMMAND ${CMAKE_COMMAND}
    "-DSDK_DIR=${HORO_GAMEPLAY_SDK_PACKAGE_DIR}"
    "-DFIXTURE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/runtime_console_sdk"
    "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/runtime_console_sdk_contract"
    "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
    "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
    "-DCMAKE_LINKER=${CMAKE_LINKER}"
    "-DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}"
    "-DCMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}"
    "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
    "-DGENERATOR=${CMAKE_GENERATOR}"
    "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
    "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
    "-DBUILD_CONFIG=$<CONFIG>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RuntimeConsoleSdkContract.cmake")
set_tests_properties(HoroRuntimeConsoleSdkContract PROPERTIES LABELS "runtime;console;sdk;headless;ci-windows" RUN_SERIAL TRUE TIMEOUT 120)

add_executable(HoroModelProviderTests unit/editor/ModelProviderContractTests.cpp support/AllocationProbe.cpp)
target_compile_features(HoroModelProviderTests PRIVATE cxx_std_20)
target_include_directories(HoroModelProviderTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support ${CMAKE_CURRENT_SOURCE_DIR}/unit/mcp)
target_link_libraries(HoroModelProviderTests PRIVATE HoroEngine::ModelProviderAdapters HoroMcpEditorAgentToolsInternal
    HoroEngine::McpController HoroEngine::Security Catch2::Catch2WithMain)
add_test(NAME HoroModelProviderContractTests
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/python/model_provider_http_fixture.py"
            "$<TARGET_FILE:HoroModelProviderTests>" "$<TARGET_FILE_DIR:HoroModelProviderTests>")
set_tests_properties(HoroModelProviderContractTests PROPERTIES LABELS "unit;agent;headless" TIMEOUT 60)

add_executable(HoroEditorAgentTurnTests
    unit/editor/AgentTurnTests.cpp
    unit/editor/AgentContextTests.cpp
    unit/editor/AgentBackgroundTurnTests.cpp
    unit/editor/EditorLocalAgentContextTests.cpp
    unit/editor/ImmersiveAuthoringContextTests.cpp
    unit/editor/ImmersiveSpeechTranscriptionTests.cpp
    unit/editor/ImmersiveSpeechWorkerTests.cpp
    "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/ImmersiveAuthoringContext.cpp"
    "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/ImmersiveCommandEnvelope.cpp"
    "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/ImmersiveSpeechTranscription.cpp"
    "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/ImmersiveSpeechWorker.cpp"
    "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/EditorLocalAgentContext.cpp")
target_include_directories(HoroEditorAgentTurnTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/unit/mcp")
target_link_libraries(HoroEditorAgentTurnTests PRIVATE HoroMcpEditorAgentToolsInternal HoroMcpEditorCommandsInternal HoroEngine::McpController
    HoroEngine::McpProjectCodeQuery HoroEngine::EditorServices HoroEditorAgentHistoryInternal HoroEngine::PlatformProjectReadFiles
    HoroEngine::XRApi HoroEngine::SceneSourceModel HoroAudioCaptureBuffer HoroEngine::Security)
if(TARGET HoroGui)
    target_compile_definitions(HoroEditorAgentTurnTests PRIVATE HORO_TEST_IMMERSIVE_WORKSPACE=1)
    target_include_directories(HoroEditorAgentTurnTests PRIVATE "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(HoroEditorAgentTurnTests PRIVATE HoroEngine::Gui HoroEngine::AISceneIntegration HoroEngine::DecisionCookHost)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    set(_HORO_TEST_MAC_SPEECH_SOURCE "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/MacOnDeviceSpeechProvider.mm")
    set_source_files_properties("${_HORO_TEST_MAC_SPEECH_SOURCE}" PROPERTIES
        LANGUAGE CXX COMPILE_OPTIONS "-x;objective-c++;-fobjc-arc")
    target_sources(HoroEditorAgentTurnTests PRIVATE "${_HORO_TEST_MAC_SPEECH_SOURCE}" unit/editor/MacOnDeviceSpeechProviderTests.cpp)
    target_link_libraries(HoroEditorAgentTurnTests PRIVATE "-framework Speech" "-framework AVFoundation" "-framework Foundation")
endif()
horo_register_catch_test(HoroEditorAgentTurnTests LABELS "unit;agent;headless;ci-windows")

add_executable(HoroEditorAgentHistoryTests unit/editor/AgentConversationStoreTests.cpp)
target_link_libraries(HoroEditorAgentHistoryTests PRIVATE HoroEditorAgentHistoryInternal HoroEngine::Platform)
horo_register_catch_test(HoroEditorAgentHistoryTests LABELS "unit;agent;headless;ci-windows")

add_executable(HoroPackageValidationTests
    unit/packages/GameplaySourceLibraryTests.cpp
    unit/packages/PackageInstallTests.cpp
    unit/packages/PackageDependencyResolverTests.cpp
    unit/packages/PackageLockfileTests.cpp
    unit/packages/PackageRequestTests.cpp
    unit/packages/PackagePathTests.cpp
    unit/packages/PackageArchiveTests.cpp
    unit/packages/PackageCacheTests.cpp
    unit/packages/PackageFileManifestTests.cpp
    unit/packages/PackageRestoreTests.cpp
    unit/packages/PackageSignedOfflineRestoreTests.cpp
    unit/packages/PackagePublisherVerificationTests.cpp)
target_sources(HoroPackageValidationTests PRIVATE unit/packages/HostSignatureDocumentTests.cpp)
target_link_libraries(HoroPackageValidationTests PRIVATE HoroEngine::Packages HoroEngine::PackageSecurity HoroEngine::Platform HoroHostSignatureDocuments nlohmann_json::nlohmann_json miniz)
target_include_directories(HoroPackageValidationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroPackageValidationTests PRIVATE MbedTLS::mbedcrypto)
horo_register_catch_test(HoroPackageValidationTests LABELS "packages;headless")

if (HORO_ENABLE_IMGUI_UI_TESTS)
    if (NOT TARGET HoroThirdPartyImGui)
        message(FATAL_ERROR "HoroEditorUiAutomationTests requires instrumented HoroThirdPartyImGui")
    endif ()
    get_target_property(HORO_IMGUI_TEST_ENGINE_DEFINITIONS HoroThirdPartyImGui COMPILE_DEFINITIONS)
    if (NOT "IMGUI_ENABLE_TEST_ENGINE" IN_LIST HORO_IMGUI_TEST_ENGINE_DEFINITIONS)
        message(FATAL_ERROR "HoroEditorUiAutomationTests requires IMGUI_ENABLE_TEST_ENGINE")
    endif ()

    add_executable(HoroEditorUiAutomationTests
            gui/EditorUiAutomationHarnessTests.cpp
            gui/FullEditorUiAutomationScenarios.cpp
            gui/PhysicsInspectorUiScenarios.cpp
            gui/PackageModalUiTests.cpp
            gui/InspectorCharacterUiTests.cpp
            gui/SourceEditorToolsUiTests.cpp
            gui/UiCanvasPreviewUiScenarios.cpp
            helpers/editor_ui/EditorUiTestHarness.cpp
            helpers/editor_ui/EditorUiTestSurface.cpp
            helpers/editor_ui/InteractiveEditorUiTestRenderer.cpp
            helpers/editor_ui/FullEditorUiTestActions.cpp
            helpers/editor_ui/FullEditorUiTestHost.cpp
            helpers/editor_ui/FullEditorUiTestSetups.cpp
    )
    target_include_directories(HoroEditorUiAutomationTests PRIVATE
            ${PROJECT_SOURCE_DIR}/tests/helpers/editor_ui
            ${PROJECT_SOURCE_DIR}/tests/support
            ${PROJECT_SOURCE_DIR}/src
            ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace
            ${imgui_test_engine_SOURCE_DIR}
            ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine
    )
    target_compile_definitions(HoroEditorUiAutomationTests PRIVATE
            HORO_PROJECT_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
            HORO_GAMEPLAY_SDK_PACKAGE_DIR="${HORO_GAMEPLAY_SDK_PACKAGE_DIR}"
            HORO_GAMEPLAY_CXX_COMPILER="${CMAKE_CXX_COMPILER}"
            HORO_TEST_CMAKE_GENERATOR="${CMAKE_GENERATOR}"
    )
    target_link_libraries(HoroEditorUiAutomationTests PRIVATE
            HoroEngine::Gui
            HoroEngine::AISceneIntegration
            HoroEngine::DecisionCookHost
            HoroUiInspectorInternal
            HoroEditorUiStyleHostInternal
            HoroEngine::PlatformProjectReadFiles
            HoroEngine::ProjectMigrations
            HoroEngine::RenderFrontend
            HoroEngine::PackageApplication
            HoroEngine::EditorPackageAdapters
            HoroThirdParty::ImGui
            nlohmann_json::nlohmann_json
            miniz
    )
    if (HORO_BUILD_RENDER_OPENGL)
        target_sources(HoroEditorUiAutomationTests PRIVATE
                helpers/editor_ui/InteractiveOpenGlEditorUiTestSurface.cpp
        )
        target_compile_definitions(HoroEditorUiAutomationTests PRIVATE
                HORO_UI_TEST_HAS_INTERACTIVE_OPENGL=1
        )
        target_link_libraries(HoroEditorUiAutomationTests PRIVATE
                HoroEngine::EditorViewportOpenGL
        )
    endif ()
    if (HORO_BUILD_RENDER_METAL)
        target_sources(HoroEditorUiAutomationTests PRIVATE
                helpers/editor_ui/InteractiveMetalEditorUiTestSurface.mm
        )
        target_compile_definitions(HoroEditorUiAutomationTests PRIVATE
                HORO_UI_TEST_HAS_INTERACTIVE_METAL=1
        )
        target_link_libraries(HoroEditorUiAutomationTests PRIVATE
                HoroEngine::EditorViewportMetal
        )
    endif ()
    horo_register_catch_test(HoroEditorUiAutomationTests
            LABELS "gui;headless;imgui"
            PROPERTIES TIMEOUT 120
    )
endif ()

add_executable(HoroAndroidInputTests unit/platform/AndroidInputTests.cpp)
target_compile_features(HoroAndroidInputTests PRIVATE cxx_std_20)
target_link_libraries(HoroAndroidInputTests PRIVATE HoroEngine::AndroidInputIntegration)
horo_register_catch_test(HoroAndroidInputTests LABELS "unit;input;platform;headless;lifecycle")

add_executable(HoroInputTests
        unit/runtime/input/GameplayInputFrameTests.cpp
        unit/runtime/input/InputTests.cpp
        unit/runtime/input/InputRebindingTests.cpp
        unit/runtime/input/RawAxisCaptureTests.cpp
        unit/runtime/input/InputPresentationTests.cpp
        unit/runtime/input/InputCollectionTests.cpp
        support/AllocationProbe.cpp
        unit/runtime/input/InputContextTests.cpp
        unit/runtime/input/TextInputTests.cpp
)
target_include_directories(HoroInputTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(HoroInputTests PRIVATE cxx_std_20)
target_link_libraries(HoroInputTests PRIVATE HoroEngine::Input)
add_executable(HoroRuntimeUiInputTests
        unit/runtime/input/RuntimeUiTextInputTests.cpp
        unit/runtime/input/RuntimeUiNavigationTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiInputTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiInputTests PRIVATE ${PROJECT_SOURCE_DIR}/src/runtime/ui/input)
target_include_directories(HoroRuntimeUiInputTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiInputTests PRIVATE HoroEngine::RuntimeUiInput)
horo_register_catch_test(HoroRuntimeUiInputTests LABELS "unit;input;runtime_ui;headless")
add_executable(HoroRuntimeUiInputDebuggerTests
        unit/runtime/input/UiInputDebuggerTests.cpp
        unit/runtime/input/UiInputDebuggerLifecycleTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiInputDebuggerTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiInputDebuggerTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiInputDebuggerTests PRIVATE HoroEngine::RuntimeUiInput)
horo_register_catch_test(HoroRuntimeUiInputDebuggerTests LABELS "unit;input;runtime_ui;headless;lifecycle")
add_executable(HoroRuntimeUiInputDebuggerContractConsumer support/RuntimeUiInputDebuggerContractConsumer.cpp)
target_compile_features(HoroRuntimeUiInputDebuggerContractConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiInputDebuggerContractConsumer PRIVATE HoroEngine::RuntimeUiInput)
add_test(NAME HoroRuntimeUiInputDebuggerContractConsumer COMMAND HoroRuntimeUiInputDebuggerContractConsumer)
set_tests_properties(HoroRuntimeUiInputDebuggerContractConsumer PROPERTIES LABELS "unit;input;runtime_ui;headless;public_headers;ci-windows")
add_executable(HoroRuntimeUiNavigationPublicHeaderConsumer support/RuntimeUiNavigationPublicHeaderConsumer.cpp)
target_compile_features(HoroRuntimeUiNavigationPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiNavigationPublicHeaderConsumer PRIVATE HoroEngine::RuntimeUiInput)
add_test(NAME HoroRuntimeUiNavigationPublicHeaderConsumer COMMAND HoroRuntimeUiNavigationPublicHeaderConsumer)
set_tests_properties(HoroRuntimeUiNavigationPublicHeaderConsumer PROPERTIES LABELS "unit;input;runtime_ui;headless")
add_executable(HoroRuntimeUiPointerPublicHeaderConsumer support/RuntimeUiPointerPublicHeaderConsumer.cpp)
target_compile_features(HoroRuntimeUiPointerPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiPointerPublicHeaderConsumer PRIVATE HoroEngine::RuntimeUiInput)
add_test(NAME HoroRuntimeUiPointerPublicHeaderConsumer COMMAND HoroRuntimeUiPointerPublicHeaderConsumer)
set_tests_properties(HoroRuntimeUiPointerPublicHeaderConsumer PROPERTIES LABELS "unit;runtime_ui;headless;public_headers;ci-windows")
if (HORO_BUILD_INPUT_SDL3)
    add_executable(HoroInputSdlTests
            unit/runtime/input/SdlGamepadTests.cpp
            unit/runtime/input/SdlTextInputTests.cpp
            unit/runtime/input/SdlTouchInputTests.cpp
            unit/runtime/input/SdlGyroscopeInputTests.cpp
    )
    target_compile_features(HoroInputSdlTests PRIVATE cxx_std_20)
    target_include_directories(HoroInputSdlTests PRIVATE ${PROJECT_SOURCE_DIR}/src/runtime/input/sdl)
    target_link_libraries(HoroInputSdlTests PRIVATE HoroEngine::InputSdl ${HORO_SDL3_TARGET})
    horo_register_catch_test(HoroInputSdlTests LABELS "unit;input;sdl;headless")
endif ()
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
add_test(NAME HoroNetworkChaosBoundaryTest COMMAND "${CMAKE_COMMAND}"
    "-DHORO_ENGINE_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
    "-DHORO_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/network-chaos-boundary"
    -P "${PROJECT_SOURCE_DIR}/tests/cmake/RunNetworkChaosBoundaryTest.cmake")
set_tests_properties(HoroNetworkChaosBoundaryTest PROPERTIES LABELS "architecture;network;headless")
add_executable(HoroNetworkChaosHarnessTests unit/runtime/networking/NetworkChaosHarnessTests.cpp)
target_compile_features(HoroNetworkChaosHarnessTests PRIVATE cxx_std_20)
target_include_directories(HoroNetworkChaosHarnessTests PRIVATE
    ${PROJECT_SOURCE_DIR}/tests/support
    ${PROJECT_SOURCE_DIR}/tests/unit/runtime/networking
    ${PROJECT_SOURCE_DIR}/tests/integration/network)
target_link_libraries(HoroNetworkChaosHarnessTests PRIVATE HoroEngine::NetworkRuntime HoroEngine::NetworkChaosHarness MbedTLS::mbedcrypto)
horo_register_catch_test(HoroNetworkChaosHarnessTests LABELS "unit;network;headless;chaos")

if(HORO_BUILD_NETWORK_GNS)
    add_executable(HoroNetworkTransportGnsTests
            support/AllocationProbe.cpp
            unit/runtime/networking/GnsTransportTests.cpp
            unit/runtime/networking/GnsTransportLaneFailureTests.cpp
            unit/runtime/networking/GnsTransportQualificationTests.cpp
            unit/runtime/networking/GnsPendingCloseTests.cpp
            unit/runtime/networking/GnsNativeSecurityTests.cpp
    )
    target_compile_features(HoroNetworkTransportGnsTests PRIVATE cxx_std_20)
    target_include_directories(HoroNetworkTransportGnsTests PRIVATE ${PROJECT_SOURCE_DIR}/src/runtime/networking/gns ${PROJECT_SOURCE_DIR}/tests/support)
    target_include_directories(HoroNetworkTransportGnsTests PRIVATE "${HORO_GNS_SELECTED_SOURCE_DIR}/src/steamnetworkingsockets")
    target_compile_definitions(HoroNetworkTransportGnsTests PRIVATE $<$<PLATFORM_ID:Windows>:NOMINMAX>)
    target_link_libraries(HoroNetworkTransportGnsTests PRIVATE GameNetworkingSockets::static c-ares::cares)
    target_link_libraries(HoroNetworkTransportGnsTests PRIVATE HoroEngine::NetworkTransportGNS)
    horo_register_catch_test(HoroNetworkTransportGnsTests LABELS "unit;network;gns;socket")
endif()
add_executable(HoroPlayTopologyTests unit/application/PlayTopologyTests.cpp)
target_compile_features(HoroPlayTopologyTests PRIVATE cxx_std_20)
target_link_libraries(HoroPlayTopologyTests PRIVATE HoroEngine::PlayTopologyApplication HoroEngine::Platform nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroPlayTopologyTests LABELS "unit;network;play_topology;headless")
add_executable(HoroPlayTopologyPublicHeaderConsumer support/PlayTopologyPublicHeaderConsumer.cpp)
target_compile_features(HoroPlayTopologyPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPlayTopologyPublicHeaderConsumer PRIVATE HoroEngine::PlayTopologyApplication)
add_test(NAME HoroPlayTopologyPublicHeaderConsumer COMMAND HoroPlayTopologyPublicHeaderConsumer)

add_executable(HoroNetworkDebuggerTests
    support/AllocationProbe.cpp
    unit/runtime/networking/NetworkDebuggerTests.cpp
)
target_include_directories(HoroNetworkDebuggerTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroNetworkDebuggerTests PRIVATE HoroEngine::NetworkDebuggerApplication HoroEngine::NetworkRuntime HoroEngine::NetworkTransportNull HoroEngine::NetworkChaosHarness)
horo_register_catch_test(HoroNetworkDebuggerTests LABELS "unit;network;debugger;headless")
add_executable(HoroNetworkDebuggerPublicHeaderConsumer support/NetworkDebuggerPublicHeaderConsumer.cpp)
target_compile_features(HoroNetworkDebuggerPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroNetworkDebuggerPublicHeaderConsumer PRIVATE HoroEngine::NetworkDebuggerApplication)
add_test(NAME HoroNetworkDebuggerPublicHeaderConsumer COMMAND HoroNetworkDebuggerPublicHeaderConsumer)

add_executable(HoroNetworkRuntimeTests
        unit/runtime/networking/AdmissionProtectionTests.cpp
        unit/runtime/networking/InboundMessageDispatcherTests.cpp
        unit/runtime/networking/AuthenticationSessionAdapterTests.cpp
        unit/runtime/networking/NetworkModeCompositionTests.cpp
        unit/runtime/networking/NetworkWorldBindingTests.cpp
        unit/runtime/networking/NetworkPrefabLifecycleTests.cpp
        unit/runtime/networking/NetworkAuthoredScenePageTests.cpp
        unit/runtime/networking/NetworkDiagnosticsTests.cpp
        unit/runtime/networking/HandshakeNegotiationTests.cpp
        unit/runtime/networking/NetworkObjectMappingTests.cpp
        unit/runtime/networking/NetworkTickAlignmentTests.cpp
        unit/runtime/networking/PeerSessionLifecycleTests.cpp
        unit/runtime/networking/ReplicationWorldLifecycleTests.cpp
        unit/runtime/networking/RpcGameplayDispatchTests.cpp
        unit/runtime/networking/RpcGameplayDispatchLifecycleTests.cpp
        unit/runtime/networking/RpcAuthorizationPolicyTests.cpp
        unit/runtime/networking/RpcParameterPolicyTests.cpp
)
target_compile_features(HoroNetworkRuntimeTests PRIVATE cxx_std_20)
target_link_libraries(HoroNetworkRuntimeTests PRIVATE HoroNetworkModeHostInternal HoroEngine::NetworkChaosHarness)
target_link_libraries(HoroNetworkRuntimeTests PRIVATE HoroEngine::NetworkRuntime HoroEngine::NetworkTransportNull)
horo_register_catch_test(HoroNetworkRuntimeTests LABELS "unit;network;headless")
add_executable(HoroReplicationStateCaptureTests
        support/AllocationProbe.cpp
        unit/runtime/networking/ReplicationStateCaptureTests.cpp
        unit/runtime/networking/ReplicationCaptureContainerTests.cpp
        unit/runtime/networking/ReplicationCaptureSchedulingTests.cpp
        unit/runtime/networking/SceneReplicationCommitSourceTests.cpp
)
target_compile_features(HoroReplicationStateCaptureTests PRIVATE cxx_std_20)
target_include_directories(HoroReplicationStateCaptureTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroReplicationStateCaptureTests PRIVATE HoroEngine::NetworkRuntime)
horo_register_catch_test(HoroReplicationStateCaptureTests LABELS "unit;network;headless;replication_capture")
add_executable(HoroReplicationStateCodecTests
        unit/runtime/networking/ReplicationStateCodecTests.cpp
        unit/runtime/networking/ReplicationStateCodecLifecycleTests.cpp
        unit/runtime/networking/ReplicationStateCodecProjectionTests.cpp
        unit/runtime/networking/ReplicationStateCodecSceneTests.cpp
        unit/runtime/networking/ReplicationStateCodecFaultTests.cpp
)
target_compile_features(HoroReplicationStateCodecTests PRIVATE cxx_std_20)
target_link_libraries(HoroReplicationStateCodecTests PRIVATE HoroEngine::NetworkRuntime)
horo_register_catch_test(HoroReplicationStateCodecTests LABELS "unit;network;headless;replication_codec")

add_executable(HoroReplicationInboundApplyTests
        unit/runtime/networking/ReplicationInboundApplyTests.cpp
        unit/runtime/networking/NetworkInitialStateStreamTests.cpp
)
target_compile_features(HoroReplicationInboundApplyTests PRIVATE cxx_std_20)
target_link_libraries(HoroReplicationInboundApplyTests PRIVATE HoroEngine::NetworkRuntime HoroEngine::NetworkTransportNull HoroEngine::NetworkChaosHarness)
horo_register_catch_test(HoroReplicationInboundApplyTests LABELS "unit;network;headless;replication_apply")

add_executable(HoroReplicationSnapshotHistoryTests unit/runtime/networking/ReplicationSnapshotHistoryTests.cpp)
target_compile_features(HoroReplicationSnapshotHistoryTests PRIVATE cxx_std_20)
target_link_libraries(HoroReplicationSnapshotHistoryTests PRIVATE HoroEngine::NetworkRuntime)
horo_register_catch_test(HoroReplicationSnapshotHistoryTests LABELS "unit;network;headless;replication_history")

add_executable(HoroNetworkModePublicHeaderConsumer support/NetworkModePublicHeaderConsumer.cpp)
target_compile_features(HoroNetworkModePublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroNetworkModePublicHeaderConsumer PRIVATE HoroEngine::NetworkRuntime)
add_test(NAME HoroNetworkModePublicHeaderConsumer COMMAND HoroNetworkModePublicHeaderConsumer)
set_tests_properties(HoroNetworkModePublicHeaderConsumer PROPERTIES LABELS "unit;network;headless")
add_executable(HoroNetworkModeHostIntegrationTests
    integration/network/NetworkModeBindingCallbacksTests.cpp
    integration/network/NetworkInitialStateProductTests.cpp
    integration/network/NetworkInitialStatePrefabProductTests.cpp
        integration/network/NetworkModeHostIntegrationTests.cpp
        integration/network/NetworkProductPrefabTests.cpp
        integration/network/NetworkProductSessionTests.cpp
        integration/network/NetworkPendingConnectionTests.cpp
        integration/network/NetworkProductAdmissionTests.cpp
        integration/network/NetworkAdmissionBoundaryTests.cpp
    integration/network/NetworkAdmissionObserverTests.cpp
)
target_compile_features(HoroNetworkModeHostIntegrationTests PRIVATE cxx_std_20)
target_link_libraries(HoroNetworkModeHostIntegrationTests PRIVATE HoroNetworkModeHostInternal)
target_compile_definitions(HoroNetworkModeHostIntegrationTests PRIVATE HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>)
target_include_directories(HoroNetworkModeHostIntegrationTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/unit/runtime/networking)
target_link_libraries(HoroNetworkModeHostIntegrationTests PRIVATE HoroNetworkProductHost HoroEngine::NetworkTransportNull
    HoroEngine::Platform HoroEngine::SceneCook MbedTLS::mbedcrypto)
if(HORO_BUILD_NETWORK_GNS)
    target_sources(HoroNetworkModeHostIntegrationTests PRIVATE integration/network/NetworkGnsProductProvisioningTests.cpp)
    target_link_libraries(HoroNetworkModeHostIntegrationTests PRIVATE HoroEngine::NetworkTransportGNS HoroNetworkTransportGNSFactoryInternal)
    # Private qualification-only PKI: no native header or secret provisioning API is installed or exported by Horo.
    add_library(HoroGnsNativeQualificationSupport STATIC integration/network/gns/GnsQualificationIssuer.cpp)
    target_compile_features(HoroGnsNativeQualificationSupport PUBLIC cxx_std_20)
    target_include_directories(HoroGnsNativeQualificationSupport PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/integration/network/gns)
    target_include_directories(HoroGnsNativeQualificationSupport PRIVATE
        "${HORO_GNS_SELECTED_SOURCE_DIR}/src/common" "${HORO_GNS_SELECTED_SOURCE_DIR}/src/public"
        "${HORO_GNS_SELECTED_SOURCE_DIR}/src/steamnetworkingsockets" "${horo_gns_BINARY_DIR}/src")
    target_compile_definitions(HoroGnsNativeQualificationSupport PRIVATE VALVE_CRYPTO_ENABLE_25519 VALVE_CRYPTO_OPENSSL VALVE_CRYPTO_25519_OPENSSLEVP)
    target_link_libraries(HoroGnsNativeQualificationSupport PUBLIC HoroNetworkTransportGNSFactoryInternal
        PRIVATE HoroEngine::Platform GameNetworkingSockets::static protobuf::libprotobuf MbedTLS::mbedcrypto)
    add_executable(HoroGnsSecureProductChild integration/network/gns/GnsSecureProductChild.cpp
        integration/network/gns/GnsAuthoritativeAiSupport.cpp)
    target_compile_features(HoroGnsSecureProductChild PRIVATE cxx_std_20)
    target_link_libraries(HoroGnsSecureProductChild PRIVATE HoroNetworkModeHostInternal)
    target_compile_definitions(HoroGnsSecureProductChild PRIVATE HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>)
    target_include_directories(HoroGnsSecureProductChild PRIVATE ${PROJECT_SOURCE_DIR}/tests/unit/runtime/networking
        ${PROJECT_SOURCE_DIR}/tests/unit/runtime/animation ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroGnsSecureProductChild PRIVATE HoroGnsNativeQualificationSupport HoroNetworkProductHost
        HoroEngine::NetworkTransportGNS HoroEngine::NetworkTransportNull HoroEngine::Platform HoroEngine::AnimationCookedAssets
        HoroEngine::AnimationGraphSourceCodec
        MbedTLS::mbedcrypto Catch2::Catch2)
    if(UNIX AND HORO_BUILD_PHYSICS_NATIVE)
        target_sources(HoroNetworkModeHostIntegrationTests PRIVATE integration/network/gns/GnsNativeProductPairTests.cpp)
        target_link_libraries(HoroNetworkModeHostIntegrationTests PRIVATE HoroGnsNativeQualificationSupport)
        target_compile_definitions(HoroNetworkModeHostIntegrationTests PRIVATE HORO_GNS_PRODUCT_CHILD="$<TARGET_FILE:HoroGnsSecureProductChild>")
        add_dependencies(HoroNetworkModeHostIntegrationTests HoroGnsSecureProductChild)
    else()
        message(STATUS "Native secure pair runtime qualification requires native Physics and provable owner-only POSIX fixture files")
    endif()
endif()
if(HORO_BUILD_NETWORK_GNS AND UNIX AND HORO_BUILD_PHYSICS_NATIVE)
    # The signed two-process cases share one qualification listener in the host network namespace.
    horo_register_catch_test(HoroNetworkModeHostIntegrationTests LABELS "integration;network;headless"
        PROPERTIES RESOURCE_LOCK horo-gns-native-loopback)
else()
    horo_register_catch_test(HoroNetworkModeHostIntegrationTests LABELS "integration;network;headless")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND Python3_Interpreter_FOUND)
    add_test(NAME HoroXRPackageLaunchContract
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/integration/xr_package_launch_contract.py"
                "$<TARGET_FILE:horo-engine>")
    set_tests_properties(HoroXRPackageLaunchContract PROPERTIES TIMEOUT 25 LABELS "xr;native;qualification")
endif()

add_test(NAME HoroNetworkStandaloneProductLaunch COMMAND $<TARGET_FILE:horo-engine> --run-network-product standalone 2)
set_tests_properties(HoroNetworkStandaloneProductLaunch PROPERTIES LABELS "integration;network;headless;product")
add_test(NAME HoroNetworkGameplayPurposeRequiresAuthority
    COMMAND "${CMAKE_COMMAND}" "-DENGINE=$<TARGET_FILE:horo-engine>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/NetworkProductPurposeContract.cmake")
set_tests_properties(HoroNetworkGameplayPurposeRequiresAuthority PROPERTIES LABELS "integration;network;headless;product" TIMEOUT 30)
if(HORO_BUILD_NETWORK_GNS)
    add_test(NAME HoroNetworkDedicatedProductLaunch COMMAND $<TARGET_FILE:horo-engine> --run-network-product dedicated 1 127.0.0.1:38981 --transport-qualification)
    set_tests_properties(HoroNetworkDedicatedProductLaunch PROPERTIES LABELS "integration;network;headless;product")
    add_test(NAME HoroNetworkClientProductLaunch COMMAND $<TARGET_FILE:horo-engine> --run-network-product client 2 127.0.0.1:38982 --transport-qualification)
    set_tests_properties(HoroNetworkClientProductLaunch PROPERTIES LABELS "integration;network;headless;product")
    add_test(NAME HoroNetworkListenProductLaunch COMMAND $<TARGET_FILE:horo-engine> --run-network-product listen 2 127.0.0.1:38983 127.0.0.1:38983 --transport-qualification)
    set_tests_properties(HoroNetworkListenProductLaunch PROPERTIES LABELS "integration;network;headless;product")
else()
    add_test(NAME HoroNetworkUnsupportedProductMode COMMAND $<TARGET_FILE:horo-engine> --run-network-product dedicated 1 127.0.0.1:38981 --transport-qualification)
    set_tests_properties(HoroNetworkUnsupportedProductMode PROPERTIES WILL_FAIL TRUE LABELS "integration;network;headless;product")
endif()
add_test(NAME HoroNetworkInvalidProductMode COMMAND $<TARGET_FILE:horo-engine> --run-network-product invalid 1)
set_tests_properties(HoroNetworkInvalidProductMode PROPERTIES WILL_FAIL TRUE LABELS "integration;network;headless;product")
add_test(NAME HoroNetworkInvalidProductFrames COMMAND $<TARGET_FILE:horo-engine> --run-network-product standalone 10001)
set_tests_properties(HoroNetworkInvalidProductFrames PROPERTIES WILL_FAIL TRUE LABELS "integration;network;headless;product")
add_test(NAME HoroNetworkInvalidProductEndpoint COMMAND $<TARGET_FILE:horo-engine> --run-network-product dedicated 1 invalid-endpoint)
set_tests_properties(HoroNetworkInvalidProductEndpoint PROPERTIES WILL_FAIL TRUE LABELS "integration;network;headless;product")
include(${PROJECT_SOURCE_DIR}/cmake/HoroNetworkTransportComposition.cmake)
add_executable(HoroNetworkDisabledLinkProbe support/NetworkTransportLinkProbe.cpp)
horo_configure_network_transport_profile(HoroNetworkDisabledLinkProbe DISABLED)
add_executable(HoroNetworkNullLinkProbe support/NetworkTransportLinkProbe.cpp)
horo_configure_network_transport_profile(HoroNetworkNullLinkProbe HEADLESS_NULL)
foreach(_profile IN ITEMS Disabled Null)
    file(GENERATE
            OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/HoroNetwork${_profile}LinkProbe-$<CONFIG>.links"
            CONTENT "$<TARGET_PROPERTY:HoroNetwork${_profile}LinkProbe,LINK_LIBRARIES>")
    add_test(NAME HoroNetwork${_profile}LinkageContract
            COMMAND ${CMAKE_COMMAND}
                    -DPROFILE=${_profile}
                    -DMANIFEST=${CMAKE_CURRENT_BINARY_DIR}/HoroNetwork${_profile}LinkProbe-$<CONFIG>.links
                    -P ${CMAKE_CURRENT_SOURCE_DIR}/support/AssertNetworkTransportLinkage.cmake)
    set_tests_properties(HoroNetwork${_profile}LinkageContract PROPERTIES LABELS "unit;network;headless")
endforeach()
add_executable(HoroNetworkTransportCompositionTests
        unit/runtime/networking/TransportBackendCompositionTests.cpp
)
target_compile_features(HoroNetworkTransportCompositionTests PRIVATE cxx_std_20)
target_link_libraries(HoroNetworkTransportCompositionTests PRIVATE HoroEngine::NetworkRuntime HoroEngine::NetworkTransportNull)
add_dependencies(HoroNetworkTransportCompositionTests HoroNetworkDisabledLinkProbe HoroNetworkNullLinkProbe)
horo_register_catch_test(HoroNetworkTransportCompositionTests LABELS "unit;network;headless")
target_sources(HoroAudioApiPublicHeaderConsumer PRIVATE support/AudioStreamingFactoryPublicContract.cpp support/AudioSpatialPublicContract.cpp)
add_executable(HoroAudioApiTests
        support/AllocationProbe.cpp
        unit/runtime/audio/AudioAcousticQueryTests.cpp
        unit/runtime/audio/AudioAssetSchemaTests.cpp
        unit/runtime/audio/MixerAssetSchemaTests.cpp
        unit/runtime/audio/AudioSoundReferenceTests.cpp
        unit/runtime/audio/AudioStreamDecoderTests.cpp
        unit/runtime/audio/AudioStreamingServiceTests.cpp
        unit/runtime/audio/AudioStreamingCancellationTests.cpp
        unit/runtime/audio/AudioStreamingControlTests.cpp
        unit/runtime/audio/AudioBackendCapabilitiesTests.cpp
        unit/runtime/audio/AudioCallbackEventsTests.cpp
        unit/runtime/audio/AudioDeviceDiscoveryTests.cpp
        unit/runtime/audio/AudioDeviceNegotiationTests.cpp
        unit/runtime/audio/AudioDeviceTimingTests.cpp
        unit/runtime/audio/AudioFormatTests.cpp
        unit/runtime/audio/AudioFailureRecoveryTests.cpp
        unit/runtime/audio/AudioMediaFormatRegistryTests.cpp
        unit/runtime/audio/AudioIdentityTests.cpp
        unit/runtime/audio/AudioResamplerPlanTests.cpp
        unit/runtime/audio/AudioPlaybackRequestTests.cpp
        unit/runtime/audio/AudioPlanarBlockTests.cpp
        unit/runtime/audio/AudioConcurrencyGroupTests.cpp
        unit/runtime/audio/AudioVoiceAdmissionTests.cpp
        unit/runtime/audio/AudioVoiceStateMachineTests.cpp
)
target_include_directories(HoroAudioApiTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/audio/api
        ${PROJECT_SOURCE_DIR}/tests/support
)
target_compile_features(HoroAudioApiTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioApiTests PRIVATE HoroEngine::AudioApi)
horo_register_catch_test(HoroAudioApiTests LABELS "unit;audio;headless")

add_executable(HoroAudioImportTests
        unit/runtime/audio/AudioSourceImporterTests.cpp
)
target_compile_features(HoroAudioImportTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioImportTests PRIVATE HoroEngine::AudioImport)
horo_register_catch_test(HoroAudioImportTests LABELS "unit;audio;headless")
add_executable(HoroAudioCookTests
        unit/runtime/audio/AudioCookerTests.cpp
        unit/runtime/audio/AudioCookedStreamContextTests.cpp
)
target_compile_features(HoroAudioCookTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioCookTests PRIVATE HoroEngine::AudioCook HoroEngine::Platform)
target_include_directories(HoroAudioCookTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
horo_register_catch_test(HoroAudioCookTests LABELS "unit;audio;headless")
if(HORO_ENABLE_PIPEWIRE_DAEMON_TESTS)
    if(NOT TARGET HoroAudioPipeWire)
        message(FATAL_ERROR "HORO_ENABLE_PIPEWIRE_DAEMON_TESTS requires HORO_BUILD_AUDIO_PIPEWIRE")
    endif()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    find_program(HORO_PIPEWIRE_DAEMON pipewire REQUIRED)
    find_program(HORO_PIPEWIRE_SESSION_MANAGER wireplumber REQUIRED)
    find_program(HORO_PIPEWIRE_CLIENT pw-cli REQUIRED)
    find_program(HORO_PIPEWIRE_DUMP pw-dump REQUIRED)
    find_program(HORO_PIPEWIRE_METADATA pw-metadata REQUIRED)
    find_program(HORO_PIPEWIRE_DBUS_SESSION dbus-run-session REQUIRED)
    add_executable(HoroPipeWireAudioBackendTests unit/runtime/audio/PipeWireAudioBackendTests.cpp)
    target_compile_features(HoroPipeWireAudioBackendTests PRIVATE cxx_std_20)
    target_link_libraries(HoroPipeWireAudioBackendTests PRIVATE HoroAudioPipeWire Catch2::Catch2WithMain)
    add_test(NAME HoroPipeWireAudioBackendTests COMMAND "${HORO_PIPEWIRE_DBUS_SESSION}" --
        "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/integration/pipewire_native_contract.py"
        "$<TARGET_FILE:HoroPipeWireAudioBackendTests>" "${HORO_PIPEWIRE_DAEMON}" "${HORO_PIPEWIRE_SESSION_MANAGER}"
        "${HORO_PIPEWIRE_CLIENT}" "${HORO_PIPEWIRE_DUMP}" "${HORO_PIPEWIRE_METADATA}")
    set_tests_properties(HoroPipeWireAudioBackendTests PROPERTIES LABELS "audio;native;pipewire" TIMEOUT 45)
endif()

add_executable(HoroAudioBackendContractTests
        support/AllocationProbe.cpp
        unit/runtime/audio/AudioBackendContractTests.cpp
        unit/runtime/audio/AudioCaptureBufferTests.cpp
        unit/runtime/audio/AudioCaptureMonitorTests.cpp
)
target_compile_features(HoroAudioBackendContractTests PRIVATE cxx_std_20)
target_include_directories(HoroAudioBackendContractTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroAudioBackendContractTests PRIVATE HoroAudioBackendContract HoroAudioCaptureBuffer Threads::Threads)
horo_register_catch_test(HoroAudioBackendContractTests LABELS "unit;audio;headless")
add_executable(HoroAudioWatchdogTests
        unit/runtime/audio/AudioCallbackWatchdogTests.cpp
)
target_compile_features(HoroAudioWatchdogTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioWatchdogTests PRIVATE HoroAudioWatchdog)
horo_register_catch_test(HoroAudioWatchdogTests LABELS "unit;audio;headless")
add_executable(HoroAudioRealtimeSafetyHarnessTests
        support/AllocationProbe.cpp
        unit/runtime/audio/AudioRealtimeSafetyHarnessTests.cpp
)
target_include_directories(HoroAudioRealtimeSafetyHarnessTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroAudioRealtimeSafetyHarnessTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioRealtimeSafetyHarnessTests PRIVATE
        HoroAudioWatchdog HoroEngine::AudioCommands HoroEngine::AudioDsp)
horo_register_catch_test(HoroAudioRealtimeSafetyHarnessTests LABELS "unit;audio;headless;realtime-safety")
add_executable(HoroAudioNullTests
        unit/runtime/audio/NullAudioBackendTests.cpp
)
target_compile_features(HoroAudioNullTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioNullTests PRIVATE HoroEngine::AudioNull)
horo_register_catch_test(HoroAudioNullTests LABELS "unit;audio;headless")
if(HORO_BUILD_AUDIO_SDL3)
    add_executable(HoroAudioSdl3Tests
            unit/runtime/audio/Sdl3AudioBackendTests.cpp
            unit/runtime/audio/Sdl3CaptureStreamTests.cpp
    )
    target_compile_features(HoroAudioSdl3Tests PRIVATE cxx_std_20)
    target_include_directories(HoroAudioSdl3Tests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
    target_link_libraries(HoroAudioSdl3Tests PRIVATE HoroEngine::AudioSdl3 HoroApplicationAudioExport HoroEngine::Platform)
    horo_register_catch_test(HoroAudioSdl3Tests
            LABELS "unit;audio;backend"
            PROPERTIES ENVIRONMENT "SDL_AUDIODRIVER=dummy")
endif()
add_executable(HoroAudioDspTests
    unit/runtime/audio/AudioDSPNodeTests.cpp
    unit/runtime/audio/ResamplerKernelTests.cpp
    unit/runtime/audio/AudioResamplerTests.cpp
)
target_include_directories(HoroAudioDspTests PRIVATE ${PROJECT_SOURCE_DIR}/src/audio/resampling)
target_compile_features(HoroAudioDspTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioDspTests PRIVATE HoroEngine::AudioDsp)
horo_register_catch_test(HoroAudioDspTests LABELS "unit;audio;headless")
target_sources(HoroAudioPlaybackPublicHeaderConsumer PRIVATE support/AudioRepeatedPlaybackPublicContract.cpp)
add_executable(HoroAudioPlaybackTests
    support/AllocationProbe.cpp
    unit/runtime/audio/AudioVoicePlaybackTests.cpp
    unit/runtime/audio/AudioVoiceCapacityExecutionTests.cpp
    unit/runtime/audio/AudioVoiceVirtualizationTests.cpp
    unit/runtime/audio/AudioVoicePlaybackTestFixture.h
    unit/runtime/audio/AudioRepeatedPlaybackTests.cpp
    unit/runtime/audio/AudioRepeatedPlaybackLifecycleTests.cpp
    unit/runtime/audio/AudioRepeatedPlaybackTestFixture.h
    unit/runtime/audio/AudioPlaybackTestSupport.h
)
target_include_directories(HoroAudioPlaybackTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroAudioPlaybackTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioPlaybackTests PRIVATE HoroEngine::AudioPlayback HoroEngine::AudioCommands HoroEngine::AudioNull)
horo_register_catch_test(HoroAudioPlaybackTests LABELS "unit;audio;headless")
target_sources(HoroAudioVoiceRenderPublicHeaderConsumer PRIVATE support/AudioVoiceRenderPublicContract.cpp)
add_executable(HoroAudioVoiceRenderTests
    support/AllocationProbe.cpp
    unit/runtime/audio/AudioVoiceRenderRuntimeTests.cpp
    unit/runtime/audio/AudioVoiceRenderStreamTests.cpp
    unit/runtime/audio/AudioVoiceRenderNullTests.cpp
    unit/runtime/audio/AudioVoiceRenderTestFixture.h)
target_include_directories(HoroAudioVoiceRenderTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroAudioVoiceRenderTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioVoiceRenderTests PRIVATE HoroEngine::AudioVoiceRender HoroEngine::AudioNull)
horo_register_catch_test(HoroAudioVoiceRenderTests LABELS "unit;audio;headless;realtime-safety")

add_executable(HoroAudioEditorPreviewTests
    support/AllocationProbe.cpp
    unit/runtime/audio/AudioFrontendTests.cpp
    unit/runtime/audio/AudioFrontendStreamTests.cpp
    unit/runtime/audio/AudioFrontendTestFixture.h)
target_include_directories(HoroAudioEditorPreviewTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroAudioEditorPreviewTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioEditorPreviewTests PRIVATE
    HoroEngine::EditorServices HoroAudioFrontendComposition HoroEngine::AudioNull)
horo_register_catch_test(HoroAudioEditorPreviewTests LABELS "unit;audio;editor;headless;lifecycle")
add_executable(HoroAudioComponentPreviewHostTests
    unit/editor/AudioComponentPreviewHostTests.cpp
    "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/EditorAudioPreviewHost.cpp"
    "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/EditorAudioPreviewDecode.cpp"
    "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/EditorAudioPreviewPreparation.cpp")
target_compile_features(HoroAudioComponentPreviewHostTests PRIVATE cxx_std_20)
target_include_directories(HoroAudioComponentPreviewHostTests PRIVATE "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app")
target_link_libraries(HoroAudioComponentPreviewHostTests PRIVATE HoroEngine::EditorServices HoroAudioFrontendComposition
    HoroEngine::AudioImport HoroEngine::AudioNull)
if(TARGET HoroAudioSdl3)
    target_compile_definitions(HoroAudioComponentPreviewHostTests PRIVATE HORO_EDITOR_AUDIO_SDL3=1)
    target_sources(HoroAudioComponentPreviewHostTests PRIVATE unit/editor/EditorMicrophoneMonitorTests.cpp
        "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/EditorMicrophoneMonitor.cpp")
    target_link_libraries(HoroAudioComponentPreviewHostTests PRIVATE HoroEngine::AudioSdl3)
    horo_register_catch_test(HoroAudioComponentPreviewHostTests LABELS "unit;audio;editor;headless;lifecycle"
        PROPERTIES ENVIRONMENT "SDL_AUDIODRIVER=dummy")
else()
    target_compile_definitions(HoroAudioComponentPreviewHostTests PRIVATE HORO_EDITOR_AUDIO_SDL3=0)
    horo_register_catch_test(HoroAudioComponentPreviewHostTests LABELS "unit;audio;editor;headless;lifecycle")
endif()
target_sources(HoroAudioFrontendPublicHeaderConsumer PRIVATE support/AudioFrontendPublicContract.cpp)
target_sources(HoroEditorServicesPublicHeaderConsumer PRIVATE
        support/AudioEditorDocumentPublicContract.cpp
        support/WorkspaceReadSourcesPublicContract.cpp
        support/NavigationBakeWorkspacePublicConsumer.cpp)
target_sources(HoroAudioDspPublicHeaderConsumer PRIVATE support/CoreStereoSpatialPublicContract.cpp)
add_executable(HoroCoreAudioDspTests
    support/AllocationProbe.cpp
    unit/runtime/audio/CoreAudioDSPNodeTests.cpp
    unit/runtime/audio/CoreStereoSpatialRendererTests.cpp
)
target_include_directories(HoroCoreAudioDspTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroCoreAudioDspTests PRIVATE cxx_std_20)
target_link_libraries(HoroCoreAudioDspTests PRIVATE HoroEngine::AudioDsp)
horo_register_catch_test(HoroCoreAudioDspTests LABELS "unit;audio;headless")
add_executable(HoroMixerAllocationFailureWorker
        unit/runtime/audio/MixerAllocationFailureWorker.cpp
        support/AllocationProbe.cpp)
target_include_directories(HoroMixerAllocationFailureWorker PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroMixerAllocationFailureWorker PRIVATE cxx_std_20)
target_link_libraries(HoroMixerAllocationFailureWorker PRIVATE HoroEngine::AudioMixer Catch2::Catch2)
if(MSVC)
    target_compile_definitions(HoroMixerAllocationFailureWorker PRIVATE NOMINMAX)
    target_link_libraries(HoroMixerAllocationFailureWorker PRIVATE Dbghelp)
endif()
target_sources(HoroAudioMixerPublicHeaderConsumer PRIVATE support/MixerSnapshotPublicContract.cpp)
add_executable(HoroAudioMixerTests
        unit/runtime/audio/MixerSnapshotRenderTests.cpp
        unit/runtime/audio/MixerSnapshotTests.cpp
        unit/runtime/audio/MixerGraphCompilerTests.cpp
        unit/runtime/audio/MixerGraphRuntimeTests.cpp
        unit/runtime/audio/MixerRenderPlanTests.cpp
        unit/runtime/audio/MixerTestFixture.h
        support/AllocationProbe.cpp)
target_include_directories(HoroAudioMixerTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroAudioMixerTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioMixerTests PRIVATE HoroEngine::AudioMixer HoroEngine::Platform Threads::Threads)
target_compile_definitions(HoroAudioMixerTests PRIVATE
        HORO_MIXER_ALLOCATION_WORKER="$<TARGET_FILE:HoroMixerAllocationFailureWorker>")
add_dependencies(HoroAudioMixerTests HoroMixerAllocationFailureWorker)
horo_register_catch_test(HoroAudioMixerTests LABELS "unit;audio;headless;realtime-safety")
add_executable(HoroAudioOfflineTests
    support/AllocationProbe.cpp
    unit/runtime/audio/OfflineAudioRenderTests.cpp
    unit/runtime/audio/OfflineMixerRenderTests.cpp
    unit/application/audio_export/OfflineAudioExportTests.cpp
    unit/application/audio_export/AudioRecordingTests.cpp
    ${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/EditorMicrophoneRecording.cpp)
target_include_directories(HoroAudioOfflineTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroAudioOfflineTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioOfflineTests PRIVATE HoroApplicationAudioExport HoroEngine::Platform)
horo_register_catch_test(HoroAudioOfflineTests LABELS "unit;audio;headless")

add_executable(HoroAudioResamplerBenchmark EXCLUDE_FROM_ALL benchmarks/audio/ResamplerBenchmark.cpp)
target_compile_features(HoroAudioResamplerBenchmark PRIVATE cxx_std_20)
target_link_libraries(HoroAudioResamplerBenchmark PRIVATE HoroEngine::AudioDsp)

add_executable(HoroAudioMemoryTests unit/runtime/audio/AudioMemoryTests.cpp)
target_compile_features(HoroAudioMemoryTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioMemoryTests PRIVATE HoroEngine::AudioMemory)
horo_register_catch_test(HoroAudioMemoryTests LABELS "unit;audio;headless")
add_executable(HoroAudioCommandTests
    unit/runtime/audio/AudioClockTests.cpp
    unit/runtime/audio/AudioParameterAutomationTests.cpp
    unit/runtime/audio/AudioCommandTests.cpp
    unit/runtime/audio/AudioCommandBufferTests.cpp
    unit/runtime/audio/AudioCommandStagingTests.cpp
    unit/runtime/audio/AudioEventQueueTests.cpp
    unit/runtime/audio/AudioFocusPolicyTests.cpp
    unit/runtime/audio/AudioLifecycleReconcilerTests.cpp
    unit/runtime/audio/ScheduledAudioCommandBatchTests.cpp
)
target_compile_features(HoroAudioCommandTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioCommandTests PRIVATE HoroEngine::AudioCommands)
horo_register_catch_test(HoroAudioCommandTests LABELS "unit;audio;headless")
add_executable(HoroAudioMetricsTests
    support/AllocationProbe.cpp
    unit/runtime/audio/AudioMetricExtractionTests.cpp
    unit/runtime/audio/AudioMetricsTests.cpp
)
target_include_directories(HoroAudioMetricsTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroAudioMetricsTests PRIVATE cxx_std_20)
target_link_libraries(HoroAudioMetricsTests PRIVATE HoroEngine::AudioMetrics)
horo_register_catch_test(HoroAudioMetricsTests LABELS "unit;audio;headless")

add_executable(HoroCharacterSurfacePublicHeaderConsumer support/CharacterSurfacePublicHeaderConsumer.cpp)
target_compile_features(HoroCharacterSurfacePublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroCharacterSurfacePublicHeaderConsumer PRIVATE HoroEngine::Physics)
add_test(NAME HoroCharacterSurfacePublicHeaderConsumer COMMAND HoroCharacterSurfacePublicHeaderConsumer)
set_tests_properties(HoroCharacterSurfacePublicHeaderConsumer PROPERTIES LABELS "unit;physics;headless")

add_executable(HoroCharacterInputTests unit/runtime/character_input/DesiredMotionAdapterTests.cpp
    unit/runtime/character_input/DesiredMotionAdmissionTests.cpp support/AllocationProbe.cpp)
target_compile_features(HoroCharacterInputTests PRIVATE cxx_std_20)
target_include_directories(HoroCharacterInputTests PRIVATE ${PROJECT_SOURCE_DIR}/src/physics)
target_include_directories(HoroCharacterInputTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroCharacterInputTests PRIVATE HoroEngine::CharacterInput)
horo_register_catch_test(HoroCharacterInputTests LABELS "unit;character;input;headless")

add_executable(HoroPhysicsTests
        unit/runtime/physics/PhysicsSurfaceTests.cpp
        unit/runtime/physics/CharacterMovementEventTests.cpp
        unit/runtime/physics/PhysicsCellAttachmentsTests.cpp
        unit/runtime/physics/PhysicsStaticTileAdmissionTests.cpp
        support/AllocationProbe.cpp
        unit/runtime/physics/CharacterFoundationQualificationTests.cpp
        unit/runtime/physics/CharacterControllerContractsTests.cpp
        unit/runtime/physics/CharacterPropertyFuzzTests.cpp
        unit/runtime/physics/CharacterGeometryPropertyTests.cpp
        unit/runtime/physics/CharacterDiagnosticsTests.cpp
        unit/runtime/physics/CharacterDebugSnapshotTests.cpp
        unit/runtime/physics/CharacterFastPathStorageTests.cpp
        unit/runtime/physics/CharacterGroundingTests.cpp
        unit/runtime/physics/CharacterPlatformAttachmentTests.cpp
        unit/runtime/physics/CharacterPlatformMotionTests.cpp
        unit/runtime/physics/CharacterPlatformQueryFrameTests.cpp
        unit/runtime/physics/CharacterPlatformTestHelpers.h
        unit/runtime/physics/CharacterPlatformAdapterTests.cpp
        unit/runtime/physics/CharacterCollisionFilteringTests.cpp
        unit/runtime/physics/CharacterSlopeTests.cpp
        unit/runtime/physics/CharacterAirborneTests.cpp
        unit/runtime/physics/CharacterMovementQualificationTests.cpp
        unit/runtime/physics/CharacterReferenceSceneCorpusTests.cpp
        unit/runtime/physics/CharacterGeometryRobustnessTests.cpp
        unit/runtime/physics/CharacterStepTests.cpp
        unit/runtime/physics/CharacterShapeChangeTests.cpp
        unit/runtime/physics/CharacterMetricsTests.cpp
        unit/runtime/physics/CharacterWorldSettingsTests.cpp
        unit/runtime/physics/CharacterCapabilityTests.cpp
        unit/runtime/physics/CharacterCapabilityDerivationTests.cpp
        unit/runtime/physics/CharacterWorldTests.cpp
        unit/runtime/physics/CharacterWorldCommandTests.cpp
        unit/runtime/physics/CanonicalSolverTests.cpp
        unit/runtime/physics/PhysicsActivationTests.cpp
        unit/runtime/physics/PhysicsBodyDescriptorTests.cpp
        unit/runtime/physics/PhysicsBodyDynamicsTests.cpp
        unit/runtime/physics/PhysicsContinuousCollisionTests.cpp
        unit/runtime/physics/PhysicsCollisionSchemaTests.cpp
        unit/runtime/physics/PhysicsConstraintDescriptorTests.cpp
        unit/runtime/physics/PhysicsCompoundCookTests.cpp
        unit/runtime/physics/PhysicsConvexHullCookTests.cpp
        unit/runtime/physics/PhysicsCollisionCookerTests.cpp
        unit/runtime/physics/PhysicsTriangleMeshCookTests.cpp
        unit/runtime/physics/PhysicsHeightFieldCookTests.cpp
        unit/runtime/physics/PhysicsCookedShapeCacheTests.cpp
        unit/runtime/physics/PhysicsCookedShapeDescriptorTests.cpp
        unit/runtime/physics/PhysicsDeterminismPolicyTests.cpp
        unit/runtime/physics/PhysicsEventProjectionTests.cpp
        unit/runtime/physics/PhysicsDiagnosticsTests.cpp
        unit/runtime/physics/PhysicsDebugSnapshotTests.cpp
        unit/runtime/physics/PhysicsFoundationQualificationTests.cpp
        unit/runtime/physics/PhysicsHandleRegistryTests.cpp
        unit/runtime/physics/PhysicsIdentityTests.cpp
        unit/runtime/physics/PhysicsMetricsTests.cpp
        unit/runtime/physics/PhysicsMaterialAssetTests.cpp
        unit/runtime/physics/PhysicsMassPropertiesTests.cpp
        unit/runtime/physics/PhysicsPoseTests.cpp
        unit/runtime/physics/PhysicsPropertyFuzzTests.cpp
        unit/runtime/physics/PhysicsQueryTests.cpp
        unit/runtime/physics/PhysicsCapsuleQueryTests.cpp
        unit/runtime/physics/PhysicsQueryEventCapabilityTests.cpp
        unit/runtime/physics/PhysicsReferenceSceneCorpusTests.cpp
        unit/runtime/physics/PhysicsSceneActivationTests.cpp
        unit/runtime/physics/CharacterSceneActivationTests.cpp
    unit/runtime/physics/CharacterScenePlacementLifecycleTests.cpp
        unit/runtime/physics/PhysicsTriggerVolumeRuntimeTests.cpp
        unit/runtime/physics/RuntimeSceneBaselinePhysicsTests.cpp
        unit/runtime/physics/PrefabPhysicsStructuralTests.cpp
        unit/runtime/physics/PhysicsSceneContainmentTests.cpp
        unit/runtime/physics/PhysicsShapeDescriptorTests.cpp
        unit/runtime/physics/PhysicsStepPolicyTests.cpp
        unit/runtime/physics/PhysicsTransformAuthorityTests.cpp
        unit/runtime/physics/PhysicsWorldBudgetsTests.cpp
        unit/runtime/physics/PhysicsWorldConstraintMutationTests.cpp
        unit/runtime/physics/PhysicsWorldContainmentTests.cpp
        unit/runtime/physics/PhysicsWorldDescriptorTests.cpp
        unit/runtime/physics/PhysicsWorldLifecycleTests.cpp
        unit/runtime/physics/PhysicsWorldSettingsTests.cpp
        unit/runtime/physics/PhysicsWorldSolverJobTests.cpp
        unit/runtime/physics/PhysicsWorldTests.cpp
)
target_compile_features(HoroPhysicsTests PRIVATE cxx_std_20)
target_include_directories(HoroPhysicsTests PRIVATE ${PROJECT_SOURCE_DIR}/src/physics ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_definitions(HoroPhysicsTests PRIVATE HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>)
target_link_libraries(HoroPhysicsTests PRIVATE HoroEngine::PhysicsTriggerVolumeHost HoroEngine::SceneRuntimeConversion HoroEngine::SceneCook HoroEngine::Physics HoroEngine::PhysicsSceneIntegration HoroEngine::Runtime HoroEngine::Platform)
target_link_libraries(HoroPhysicsTests PRIVATE HoroCharacterScenePlacementInternal HoroPhysicsSceneHostInternal HoroScenePhysicsHost)
horo_register_catch_test(HoroPhysicsTests LABELS "unit;physics;headless")

add_executable(HoroPhysicsStateCodecTests
        support/AllocationProbe.cpp
        unit/physics/PhysicsStateConstructionCodecTests.cpp
        unit/physics/PhysicsStateConstructionManifestCodecTests.cpp
        unit/physics/PhysicsStateConstructionManifestOwnerTests.cpp
        unit/physics/PhysicsStateConstructionManifestTests.cpp
        unit/runtime/physics/PhysicsStateConstructionStorageTests.cpp
        unit/runtime/physics/PhysicsStateEnvelopeTests.cpp
        unit/runtime/physics/PhysicsStateSolverCodecTests.cpp
        unit/runtime/physics/PhysicsStatePersistentOwnerTests.cpp)
target_compile_features(HoroPhysicsStateCodecTests PRIVATE cxx_std_20)
target_include_directories(HoroPhysicsStateCodecTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/physics ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroPhysicsStateCodecTests PRIVATE HoroEngine::Physics Threads::Threads)
horo_register_catch_test(HoroPhysicsStateCodecTests LABELS "unit;physics;state;headless")

if(WIN32)
    # Only this native qualification target sees the exact non-installed Windows implementation check.
    set(_horo_windows_image_test_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/windows-process-image-test")
    file(MAKE_DIRECTORY "${_horo_windows_image_test_headers}")
    configure_file("${PROJECT_SOURCE_DIR}/src/platform/process_image/ProcessImageWindowsInternal.h"
        "${_horo_windows_image_test_headers}/ProcessImageWindowsInternal.h" COPYONLY)
    add_executable(HoroProcessImageIdentityChild support/ProcessImageIdentityWindowsChild.cpp)
    target_compile_features(HoroProcessImageIdentityChild PRIVATE cxx_std_20)
    target_link_libraries(HoroProcessImageIdentityChild PRIVATE HoroPlatformProcessImageInternal)
    add_library(HoroSystemImageFixture MODULE fixtures/platform/WindowsSystemImageFixture.c)
    set_target_properties(HoroSystemImageFixture PROPERTIES PREFIX "")
    add_executable(HoroProcessImageIdentityTests
        support/AllocationProbe.cpp unit/platform/ProcessImageIdentityWindowsTests.cpp)
    target_include_directories(HoroProcessImageIdentityTests PRIVATE
        "${_horo_windows_image_test_headers}" "${CMAKE_CURRENT_SOURCE_DIR}/support")
    target_link_libraries(HoroProcessImageIdentityTests PRIVATE HoroPlatformProcessImageInternal)
    target_compile_definitions(HoroProcessImageIdentityTests PRIVATE
        HORO_PROCESS_IMAGE_CHILD_PATH=L"$<TARGET_FILE:HoroProcessImageIdentityChild>"
        HORO_SYSTEM_IMAGE_FIXTURE_PATH=L"$<TARGET_FILE:HoroSystemImageFixture>")
    add_dependencies(HoroProcessImageIdentityTests HoroProcessImageIdentityChild HoroSystemImageFixture)
    horo_register_catch_test(HoroProcessImageIdentityTests LABELS "unit;platform;process-image;headless;ci-windows")
endif()

add_executable(HoroPhysicsStatePublicHeaderConsumer support/PhysicsStatePublicHeaderConsumer.cpp)
target_compile_features(HoroPhysicsStatePublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPhysicsStatePublicHeaderConsumer PRIVATE HoroEngine::Physics)
add_test(NAME HoroPhysicsStatePublicHeaderConsumer COMMAND HoroPhysicsStatePublicHeaderConsumer)
set_tests_properties(HoroPhysicsStatePublicHeaderConsumer PROPERTIES LABELS "unit;physics;headless;public_headers")

if(HORO_BUILD_PHYSICS_NATIVE)
    add_executable(HoroPhysicsStateWorldTests
        support/AllocationProbe.cpp
        unit/runtime/physics/PhysicsStateWorldTestSupport.cpp
        unit/runtime/physics/PhysicsStateWorldSnapshotTests.cpp
        unit/runtime/physics/PhysicsStateWorldRestoreTests.cpp
        unit/runtime/physics/PhysicsStateRuntimeRetirementTests.cpp)
    target_compile_features(HoroPhysicsStateWorldTests PRIVATE cxx_std_20)
    target_include_directories(HoroPhysicsStateWorldTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/physics ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroPhysicsStateWorldTests PRIVATE HoroEngine::Physics HoroEngine::Platform
        HoroPhysicsStateIdentityInternal HoroPlatformProcessImageInternal Threads::Threads)
    target_sources(HoroPhysicsStateWorldTests PRIVATE
        unit/runtime/physics/PhysicsStateSaveContractTests.cpp
        unit/runtime/physics/PhysicsStateConsumerContractTests.cpp)
    target_include_directories(HoroPhysicsStateWorldTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/save)
    target_link_libraries(HoroPhysicsStateWorldTests PRIVATE HoroEngine::Runtime HoroEngine::NetworkApi
        HoroEngine::PhysicsSceneIntegration)
    target_sources(HoroPhysicsStateWorldTests PRIVATE
        unit/runtime/physics/PhysicsSceneStateContinuationTests.cpp
        unit/runtime/physics/PhysicsSceneStatePendingOwnerTests.cpp
        unit/runtime/physics/PhysicsStateRestartProcessTests.cpp)
    target_link_libraries(HoroPhysicsStateWorldTests PRIVATE HoroEditorPlaySaveHostInternal HoroScenePhysicsHost
        HoroCharacterScenePlacementInternal)
    target_sources(HoroPhysicsStateWorldTests PRIVATE
        unit/runtime/physics/PhysicsSceneSaveIntegrationTests.cpp
        unit/runtime/physics/PhysicsSceneSavePrefabTests.cpp)
    target_include_directories(HoroPhysicsStateWorldTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/prefab ${CMAKE_CURRENT_SOURCE_DIR}/helpers)
    target_link_libraries(HoroPhysicsStateWorldTests PRIVATE HoroEngine::PrefabAuthoring
        HoroEngine::SceneRuntimeConversion nlohmann_json::nlohmann_json)
    target_sources(HoroPhysicsStateWorldTests PRIVATE
        unit/runtime/physics/PhysicsStateInactiveInertiaTests.cpp
        unit/runtime/physics/PhysicsStateGeometryFpTests.cpp
        unit/runtime/physics/PhysicsStateCompoundRecipeTests.cpp
        unit/runtime/physics/PhysicsStateSurfaceContinuationTests.cpp)
    horo_register_catch_test(HoroPhysicsStateWorldTests LABELS "unit;physics;state;native;headless")
    add_executable(HoroPhysicsStateNativeTests
        support/AllocationProbe.cpp
        unit/runtime/physics/PhysicsStateNativeTestSupport.cpp
        unit/runtime/physics/PhysicsStateNativeTests.cpp
        unit/runtime/physics/PhysicsStateNativeContinuationTests.cpp
        unit/runtime/physics/PhysicsStateConstructionTests.cpp
        unit/physics/PhysicsStateConstructionExportTests.cpp
        unit/physics/PhysicsStateSurfaceBindingTests.cpp
        unit/physics/PhysicsStateBodyControlTests.cpp)
    target_compile_features(HoroPhysicsStateNativeTests PRIVATE cxx_std_20)
    target_include_directories(HoroPhysicsStateNativeTests PRIVATE ${PROJECT_SOURCE_DIR}/src/physics
        ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroPhysicsStateNativeTests PRIVATE HoroEngine::Physics Jolt Threads::Threads)
    target_compile_options(HoroPhysicsStateNativeTests PRIVATE
        "$<$<CXX_COMPILER_ID:MSVC>:/GR->" "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-fno-rtti>")
    horo_register_catch_test(HoroPhysicsStateNativeTests LABELS "unit;physics;state;native;headless")
endif()

add_executable(HoroPhysicsStateHostLifecycleTests
    unit/application/PhysicsStateHostLifecycleNullTests.cpp)
target_compile_features(HoroPhysicsStateHostLifecycleTests PRIVATE cxx_std_20)
target_include_directories(HoroPhysicsStateHostLifecycleTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/physics ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroPhysicsStateHostLifecycleTests PRIVATE HoroPhysicsStateProcessBindingInternal
    HoroEditorSceneProductHost HoroNetworkProductHost HoroEngine::Physics HoroEngine::Platform)
if(HORO_BUILD_PHYSICS_NATIVE)
    target_sources(HoroPhysicsStateHostLifecycleTests PRIVATE
        unit/application/PhysicsStateHostLifecycleNativeTests.cpp
        unit/application/PhysicsStateHeadlessHostLifecycleTests.cpp)
endif()
horo_register_catch_test(HoroPhysicsStateHostLifecycleTests LABELS "unit;physics;state;host;headless")

add_test(NAME HoroCharacterPropertyFuzzTests COMMAND HoroPhysicsTests "[character-property]")
set_tests_properties(HoroCharacterPropertyFuzzTests PROPERTIES LABELS "unit;physics;character;property;fuzz;headless" TIMEOUT 90 RUN_SERIAL TRUE)
add_test(NAME HoroCharacterReferenceSceneCorpusTests COMMAND HoroPhysicsTests "[character-reference]")
set_tests_properties(HoroCharacterReferenceSceneCorpusTests PROPERTIES LABELS "unit;physics;character;reference;headless" TIMEOUT 90 RUN_SERIAL TRUE)

add_executable(HoroPrefabPhysicsGroupTests unit/runtime/physics/PrefabPhysicsGroupTests.cpp)
target_compile_features(HoroPrefabPhysicsGroupTests PRIVATE cxx_std_20)
target_compile_definitions(HoroPrefabPhysicsGroupTests PRIVATE HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>)
target_link_libraries(HoroPrefabPhysicsGroupTests PRIVATE HoroEngine::Physics)
horo_register_catch_test(HoroPrefabPhysicsGroupTests LABELS "unit;physics;prefab;headless")

add_executable(HoroPrefabPhysicsPublicHeaderConsumer support/PrefabPhysicsPublicHeaderConsumer.cpp)
target_compile_features(HoroPrefabPhysicsPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabPhysicsPublicHeaderConsumer PRIVATE HoroEngine::PhysicsSceneIntegration)
add_test(NAME HoroPrefabPhysicsPublicHeaderConsumer COMMAND HoroPrefabPhysicsPublicHeaderConsumer)

add_executable(HoroPrefabAIGroupTests unit/runtime/ai/PrefabAIGroupTests.cpp unit/runtime/ai/PrefabAIIdentityTests.cpp)
target_compile_features(HoroPrefabAIGroupTests PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabAIGroupTests PRIVATE HoroEngine::AISceneIntegration HoroEngine::Prefab)
target_include_directories(HoroPrefabAIGroupTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
horo_register_catch_test(HoroPrefabAIGroupTests LABELS "unit;ai;prefab;headless")

add_executable(HoroPrefabAIPublicHeaderConsumer support/PrefabAIPublicHeaderConsumer.cpp)
target_compile_features(HoroPrefabAIPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabAIPublicHeaderConsumer PRIVATE HoroEngine::AISceneIntegration)
add_test(NAME HoroPrefabAIPublicHeaderConsumer COMMAND HoroPrefabAIPublicHeaderConsumer)

add_executable(HoroAITests
        support/AllocationProbe.cpp
        unit/runtime/ai/AICanonicalStateTests.cpp
        unit/runtime/ai/AIIdentityTests.cpp
        unit/runtime/ai/AISceneActivationTests.cpp
        unit/runtime/ai/AISceneDecisionReservationTests.cpp
        unit/runtime/ai/DecisionGraphSceneReservationTests.cpp
        unit/runtime/ai/AISceneRestoreTests.cpp
        unit/runtime/ai/AISaveCaptureTests.cpp
        unit/runtime/ai/AISceneComponentsTests.cpp
        unit/runtime/ai/AITaskLifecycleTests.cpp
        unit/runtime/ai/BehaviorTreeTests.cpp
        unit/runtime/ai/BehaviorTreeRuntimeTests.cpp
        unit/runtime/ai/BehaviorTreeLifecycleTests.cpp
        unit/runtime/ai/BehaviorTreeAsyncTests.cpp
        unit/runtime/ai/BlackboardInstanceTests.cpp
        unit/runtime/ai/BlackboardSchemaTests.cpp
        unit/runtime/ai/DecisionAssetValidationTests.cpp
        unit/runtime/ai/DecisionWakePolicyTests.cpp
        unit/runtime/ai/StateMachineTests.cpp
        unit/runtime/ai/SymbolicPlanningTests.cpp
        unit/runtime/ai/LocalLearnedPolicyTests.cpp
        unit/runtime/ai/NpcDialogueTests.cpp
        unit/runtime/ai/EnvironmentQuerySchemaTests.cpp
        unit/runtime/ai/EnvironmentQueryContextTests.cpp
        unit/runtime/ai/EnvironmentQueryExecutionTests.cpp
        unit/runtime/ai/EnvironmentQueryQualificationTests.cpp
        unit/runtime/ai/AiReducedPopulationTests.cpp
        unit/runtime/ai/NullAIRuntimeTests.cpp
        unit/runtime/ai/PerceptionDescriptorRegistryTests.cpp
        unit/runtime/ai/PerceptionSenseProviderTests.cpp
        unit/runtime/ai/PerceptionSenseSceneTests.cpp
        unit/runtime/ai/PerceptionEventRoutingTests.cpp
        unit/runtime/ai/PerceptionFilteringTests.cpp
        unit/runtime/ai/PerceptionMemoryTests.cpp
        unit/runtime/ai/PerceptionSpatialBroadphaseTests.cpp
)
target_compile_features(HoroAITests PRIVATE cxx_std_20)
target_link_libraries(HoroAITests PRIVATE HoroEngine::AI HoroEngine::AISceneIntegration HoroEngine::AISaveIntegration HoroEngine::GameplayPerceptionIntegration HoroEngine::GameplayLua)
horo_register_catch_test(HoroAITests LABELS "unit;ai;headless")
target_include_directories(HoroAITests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)

add_executable(HoroAITaskSchedulerTests
        unit/runtime/ai/AITaskSchedulerTests.cpp
        unit/runtime/ai/AITaskSimulationProfileTests.cpp)
target_compile_features(HoroAITaskSchedulerTests PRIVATE cxx_std_20)
target_link_libraries(HoroAITaskSchedulerTests PRIVATE HoroEngine::AISceneIntegration)
target_include_directories(HoroAITaskSchedulerTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
horo_register_catch_test(HoroAITaskSchedulerTests LABELS "unit;ai;headless")

# Owning lifecycle qualification needs only this existing private state contract.
# Stage the exact header closure into a non-installed build interface; never expose a src root or add a public test hook.
set(horo_ai_qualification_internal_dir "${CMAKE_CURRENT_BINARY_DIR}/internal/ai-foundation-qualification")
file(MAKE_DIRECTORY "${horo_ai_qualification_internal_dir}")
configure_file("${PROJECT_SOURCE_DIR}/src/runtime/ai/integration/AISceneRuntimeDetail.h"
        "${horo_ai_qualification_internal_dir}/AISceneRuntimeDetail.h" COPYONLY)
add_library(HoroAISceneQualificationInternal INTERFACE)
target_include_directories(HoroAISceneQualificationInternal INTERFACE
        "$<BUILD_INTERFACE:${horo_ai_qualification_internal_dir}>")
target_link_libraries(HoroAISceneQualificationInternal INTERFACE HoroEngine::AISceneIntegration)
add_executable(HoroAIFoundationQualificationTests
        support/AllocationProbe.cpp
        unit/runtime/ai/AIFoundationLifecycleQualificationTests.cpp
        unit/runtime/ai/AIFoundationObserverQualificationTests.cpp
)
target_compile_features(HoroAIFoundationQualificationTests PRIVATE cxx_std_20)
target_link_libraries(HoroAIFoundationQualificationTests PRIVATE HoroAISceneQualificationInternal)
target_include_directories(HoroAIFoundationQualificationTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
horo_register_catch_test(HoroAIFoundationQualificationTests LABELS "unit;ai;headless;qualification")

add_executable(HoroAITaskSchedulerPublicConsumer support/AITaskSchedulerPublicConsumer.cpp)
target_compile_features(HoroAITaskSchedulerPublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroAITaskSchedulerPublicConsumer PRIVATE HoroEngine::AISceneIntegration)
add_test(NAME HoroAITaskSchedulerPublicConsumer COMMAND HoroAITaskSchedulerPublicConsumer)
set_tests_properties(HoroAITaskSchedulerPublicConsumer PROPERTIES LABELS "unit;ai;headless;ci-windows")

add_executable(HoroAISightTests
        support/AllocationProbe.cpp
        unit/runtime/ai/PerceptionSightTests.cpp
        unit/runtime/ai/PerceptionSightBatchTests.cpp
        unit/runtime/ai/PerceptionSightTestSupport.h)
target_compile_features(HoroAISightTests PRIVATE cxx_std_20)
target_link_libraries(HoroAISightTests PRIVATE HoroEngine::AISightIntegration)
target_include_directories(HoroAISightTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_compile_definitions(HoroAISightTests PRIVATE HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>)
horo_register_catch_test(HoroAISightTests LABELS "unit;ai;sight;headless")

add_executable(HoroAINavigationTests
    unit/runtime/ai/EnvironmentQueryNavigationTests.cpp
    unit/runtime/ai/AINavigationMovementTaskTests.cpp
    ${PROJECT_SOURCE_DIR}/examples/gameplay-ai/host/GuardCover.cpp)
target_compile_features(HoroAINavigationTests PRIVATE cxx_std_20)
target_include_directories(HoroAINavigationTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/support
    ${PROJECT_SOURCE_DIR}/examples/gameplay-ai/host)
target_link_libraries(HoroAINavigationTests PRIVATE HoroEngine::AINavigationIntegration HoroEngine::AISightIntegration HoroEngine::GameplayAiIntegration)
target_compile_definitions(HoroAINavigationTests PRIVATE
    HORO_TEST_NAVIGATION_NATIVE=$<BOOL:${HORO_BUILD_NAVIGATION_RECAST_DETOUR}>
    HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>)
if(HORO_BUILD_NAVIGATION_RECAST_DETOUR)
    target_link_libraries(HoroAINavigationTests PRIVATE HoroEngine::NavigationRecastDetour)
endif()
horo_register_catch_test(HoroAINavigationTests LABELS "unit;ai;navigation;headless")

add_executable(HoroAnimationPreviewTests
    support/AllocationProbe.cpp
    unit/editor/AnimationPreviewSessionTests.cpp)
target_compile_features(HoroAnimationPreviewTests PRIVATE cxx_std_20)
target_include_directories(HoroAnimationPreviewTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroAnimationPreviewTests PRIVATE HoroEngine::AnimationEditorModel)
horo_register_catch_test(HoroAnimationPreviewTests LABELS "unit;animation;editor;headless")

add_executable(HoroAnimationDocumentTests
    support/AllocationProbe.cpp
    unit/editor/AnimationGraphDocumentTests.cpp)
target_compile_features(HoroAnimationDocumentTests PRIVATE cxx_std_20)
target_include_directories(HoroAnimationDocumentTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroAnimationDocumentTests PRIVATE HoroEngine::EditorServices)
horo_register_catch_test(HoroAnimationDocumentTests LABELS "unit;animation;editor;headless")

add_executable(HoroBlackboardSchemaDocumentTests unit/editor/BlackboardSchemaDocumentTests.cpp)
target_compile_features(HoroBlackboardSchemaDocumentTests PRIVATE cxx_std_20)
target_link_libraries(HoroBlackboardSchemaDocumentTests PRIVATE HoroEngine::EditorServices)
horo_register_catch_test(HoroBlackboardSchemaDocumentTests LABELS "unit;ai;editor;headless")

# Separate allocation harness: the API suite has its own operator new counter.
add_executable(HoroAnimationGraphValueAllocationTests
        support/AllocationProbe.cpp
        unit/runtime/animation/AnimationGraphValueAllocationTests.cpp)
target_compile_features(HoroAnimationGraphValueAllocationTests PRIVATE cxx_std_20)
target_link_libraries(HoroAnimationGraphValueAllocationTests PRIVATE
        HoroEngine::AnimationRuntime HoroEngine::AnimationApi HoroEngine::AnimationGraphSourceCodec)
horo_register_catch_test(HoroAnimationGraphValueAllocationTests LABELS "unit;animation;headless;allocation")

add_executable(HoroAnimationApiTests
        unit/runtime/animation/AnimationActionTests.cpp
        unit/runtime/animation/AnimationActionNotifyTests.cpp
        unit/runtime/animation/AnimationClipEventTests.cpp
        unit/runtime/animation/AnimationClipNotifyTests.cpp
        unit/runtime/animation/AnimationSyncNotifyTests.cpp
        unit/runtime/animation/AnimationSequenceTests.cpp
        unit/runtime/animation/AnimationBlendTreeTests.cpp
        unit/runtime/animation/AnimationSyncGroupTests.cpp
        unit/runtime/animation/AnimationStateMachineTests.cpp
        unit/runtime/animation/AnimationStateGraphInstanceTests.cpp
        unit/runtime/animation/AnimationStateGraphCompilerTests.cpp
        unit/runtime/animation/AnimationGraphTests.cpp
        unit/runtime/animation/AnimationGraphBindingTests.cpp
        unit/runtime/animation/AnimationGraphInstanceTests.cpp
        unit/runtime/animation/AnimationGraphCookedProgramTests.cpp
        unit/runtime/animation/AnimationClipSceneProgramTests.cpp
        unit/runtime/animation/AnimationGraphSceneCommitTests.cpp
        unit/runtime/animation/AnimationPoseCompositionTests.cpp
        unit/runtime/animation/AnimationParameterTests.cpp
        unit/runtime/animation/AnimationGraphSourceTests.cpp
        unit/runtime/animation/AnimationCompressionTests.cpp
        unit/runtime/animation/AnimationClipTests.cpp
        unit/runtime/animation/AnimationComponentTests.cpp
        unit/runtime/animation/AnimationIdentityTests.cpp
        unit/runtime/animation/PoseStorageTests.cpp
        unit/runtime/animation/SkeletonAssetTests.cpp
        unit/runtime/animation/SkeletalMeshSkinningTests.cpp
)
target_compile_features(HoroAnimationApiTests PRIVATE cxx_std_20)
target_link_libraries(HoroAnimationApiTests PRIVATE HoroEngine::AnimationRuntime HoroEngine::AnimationApi HoroEngine::AnimationGraphSourceCodec nlohmann_json::nlohmann_json)
target_link_libraries(HoroAnimationApiTests PRIVATE HoroAnimationStateMachineInternal HoroAnimationGraphCommitInternal HoroAnimationClipProgramInternal)
horo_register_catch_test(HoroAnimationApiTests LABELS "unit;animation;headless")

add_executable(HoroAnimationHostIdentityTests
        support/AllocationProbe.cpp
        unit/application/AnimationRuntimeIdentitySourceTests.cpp)
target_compile_features(HoroAnimationHostIdentityTests PRIVATE cxx_std_20)
target_include_directories(HoroAnimationHostIdentityTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroAnimationHostIdentityTests PRIVATE HoroAnimationHostIdentityInternal Threads::Threads)
horo_register_catch_test(HoroAnimationHostIdentityTests LABELS "unit;animation;headless;host")

add_executable(HoroAnimationCookedAssetTests
        unit/runtime/animation/AnimationCookedPayloadTests.cpp)
target_compile_features(HoroAnimationCookedAssetTests PRIVATE cxx_std_20)
target_link_libraries(HoroAnimationCookedAssetTests PRIVATE
        HoroEngine::AnimationCookedAssets HoroEngine::AnimationRuntime
        HoroEngine::AnimationGraphSourceCodec nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroAnimationCookedAssetTests LABELS "unit;animation;assets;headless")

add_executable(HoroSceneAnimationRuntimeBindingTests
        unit/runtime/animation/SceneAnimationRuntimeBindingTests.cpp)
target_compile_features(HoroSceneAnimationRuntimeBindingTests PRIVATE cxx_std_20)
target_link_libraries(HoroSceneAnimationRuntimeBindingTests PRIVATE
        HoroEngine::AnimationSceneIntegration HoroEngine::Runtime HoroEngine::Foundation HoroEngine::Platform Threads::Threads)
horo_register_catch_test(HoroSceneAnimationRuntimeBindingTests LABELS "unit;animation;scene;headless")

add_executable(HoroAnimationAssetSourceTests
        unit/runtime/animation/AnimationAssetSourceTests.cpp)
target_compile_features(HoroAnimationAssetSourceTests PRIVATE cxx_std_20)
target_include_directories(HoroAnimationAssetSourceTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/support ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/animation)
target_link_libraries(HoroAnimationAssetSourceTests PRIVATE
        HoroEngine::AnimationAssetSourceCodec HoroEngine::AnimationRuntime HoroEngine::AnimationGraphSourceCodec nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroAnimationAssetSourceTests LABELS "unit;animation;source;headless")

add_executable(HoroAnimationAssetCookTests
        unit/runtime/animation/AnimationAssetCookTests.cpp)
target_compile_features(HoroAnimationAssetCookTests PRIVATE cxx_std_20)
target_include_directories(HoroAnimationAssetCookTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/support ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/animation)
target_link_libraries(HoroAnimationAssetCookTests PRIVATE
        HoroEngine::AnimationAssetCook HoroEngine::AnimationRuntime HoroEngine::AnimationGraphSourceCodec HoroEngine::Assets
        HoroEngine::Platform HoroEngine::PlatformImmutableFileStorage HoroEngine::Foundation Threads::Threads nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroAnimationAssetCookTests LABELS "unit;animation;assets;cook;headless")

add_executable(HoroSceneAnimationRuntimeTests
        support/AllocationProbe.cpp unit/runtime/animation/SceneAnimationRuntimeTests.cpp)
target_compile_features(HoroSceneAnimationRuntimeTests PRIVATE cxx_std_20)
target_include_directories(HoroSceneAnimationRuntimeTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/support ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/animation ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/ai)
target_link_libraries(HoroSceneAnimationRuntimeTests PRIVATE
        HoroEngine::GameplayAnimationScene HoroEngine::GameplayLua HoroEngine::AnimationSceneIntegration HoroEngine::AnimationAssetCook
        HoroEngine::AnimationGraphSourceCodec HoroEngine::GameplayAiIntegration
        HoroEngine::Runtime HoroEngine::Platform HoroEngine::PlatformImmutableFileStorage HoroEngine::Foundation Threads::Threads
        HoroScenePhysicsHost nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroSceneAnimationRuntimeTests LABELS "unit;animation;scene;headless")

add_executable(HoroRuntimeSceneAssetDiscoveryTests
        support/AllocationProbe.cpp
        unit/runtime/scene/RuntimeSceneAssetDiscoveryTests.cpp)
target_compile_features(HoroRuntimeSceneAssetDiscoveryTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeSceneAssetDiscoveryTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroRuntimeSceneAssetDiscoveryTests PRIVATE
        HoroEngine::RuntimeScene HoroEngine::Assets HoroEngine::Foundation HoroEngine::Platform Threads::Threads)
horo_register_catch_test(HoroRuntimeSceneAssetDiscoveryTests LABELS "unit;scene;assets;headless")

add_executable(HoroPCGTests
        unit/runtime/pcg/PCGNodeCatalogTests.cpp
        unit/runtime/pcg/PCGPointTransformationTests.cpp
        unit/runtime/pcg/PCGPointNoiseTests.cpp
        unit/runtime/pcg/PCGPointGenerationSettingsTests.cpp
        unit/runtime/pcg/PCGPointGenerationTests.cpp
        unit/runtime/pcg/PCGPointFilteringTests.cpp
        unit/runtime/pcg/PCGPointFilterCodecTests.cpp
        unit/runtime/pcg/PCGCpuEvaluatorTests.cpp
        unit/runtime/pcg/PCGCookedPlanTests.cpp
        unit/runtime/pcg/PCGPointCloudWorkspaceTests.cpp
        unit/runtime/pcg/PCGGraphAssetTests.cpp
        unit/runtime/pcg/PCGGraphValidationTests.cpp
        unit/runtime/pcg/PCGGenerationPlanTests.cpp
        unit/runtime/pcg/PCGIdentityTests.cpp
        unit/runtime/pcg/PCGPointSchemaTests.cpp
        unit/runtime/pcg/PCGProvenanceTests.cpp
        unit/runtime/pcg/PCGSpatialSnapshotTests.cpp
        unit/runtime/pcg/PCGRegistryTests.cpp
        unit/runtime/pcg/PCGAsyncOperationTests.cpp
)
target_compile_features(HoroPCGTests PRIVATE cxx_std_20)
target_link_libraries(HoroPCGTests PRIVATE HoroEngine::PCG)
target_include_directories(HoroPCGTests PRIVATE ${PROJECT_SOURCE_DIR}/src/runtime/pcg/api)
horo_register_catch_test(HoroPCGTests LABELS "unit;pcg;headless")

add_executable(HoroPCGTerrainAdapterTests
        unit/runtime/pcg/TerrainInputSnapshotTests.cpp
)
target_compile_features(HoroPCGTerrainAdapterTests PRIVATE cxx_std_20)
target_link_libraries(HoroPCGTerrainAdapterTests PRIVATE HoroEngine::PCGTerrainAdapter)
horo_register_catch_test(HoroPCGTerrainAdapterTests LABELS "unit;pcg;terrain;headless")

add_executable(HoroParticleSimulationDataTests unit/runtime/vfx/ParticleSimulationDataTests.cpp)
target_compile_features(HoroParticleSimulationDataTests PRIVATE cxx_std_20)
target_link_libraries(HoroParticleSimulationDataTests PRIVATE HoroEngine::VfxSimulationData)
horo_register_catch_test(HoroParticleSimulationDataTests LABELS "unit;vfx;headless")

add_executable(HoroGpuParticleSimulatorTests unit/runtime/vfx/GpuParticleSimulatorTests.cpp)
target_compile_features(HoroGpuParticleSimulatorTests PRIVATE cxx_std_20)
target_include_directories(HoroGpuParticleSimulatorTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroGpuParticleSimulatorTests PRIVATE HoroEngine::VfxApi)
horo_register_catch_test(HoroGpuParticleSimulatorTests LABELS "unit;vfx;headless")

add_executable(HoroVfxGpuSimulationTests
        unit/runtime/renderer/VfxGpuSimulationTests.cpp
        unit/runtime/renderer/VfxGpuReadbackPolicyTests.cpp)
target_compile_features(HoroVfxGpuSimulationTests PRIVATE cxx_std_20)
target_include_directories(HoroVfxGpuSimulationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroVfxGpuSimulationTests PRIVATE HoroEngine::VfxApi)
horo_register_catch_test(HoroVfxGpuSimulationTests LABELS "unit;renderer;vfx;headless")

add_executable(HoroVfxApiTests
        support/AllocationProbe.cpp
        unit/runtime/vfx/CpuParticleBufferTests.cpp
        unit/runtime/vfx/VfxWorldGpuTests.cpp
        unit/runtime/vfx/CpuParticleCollisionTests.cpp
        unit/runtime/vfx/CpuParticleSimulatorTests.cpp
        unit/runtime/vfx/CpuSimulationQualificationTests.cpp
        unit/runtime/vfx/CpuParticleForceQualificationTests.cpp
        unit/runtime/vfx/CpuParticleOverLifePayloadTests.cpp
        unit/runtime/vfx/CpuParticleSpawnPipelineTests.cpp
        unit/runtime/vfx/EffectInstancePoolTests.cpp
        unit/runtime/vfx/ParticleSystemDescriptorTests.cpp
        unit/runtime/vfx/VfxFoundationQualificationTests.cpp
        unit/runtime/vfx/VfxIdentityTests.cpp
        unit/runtime/vfx/VfxQualityPolicyTests.cpp
        unit/runtime/vfx/VfxSpawnRequestTests.cpp
        unit/runtime/vfx/VfxWorldSpawnTests.cpp
)
target_compile_features(HoroVfxApiTests PRIVATE cxx_std_20)
set(HORO_VFX_WORLD_TEST_INTERNALS "${CMAKE_CURRENT_BINARY_DIR}/vfx_world_test_internals")
file(MAKE_DIRECTORY "${HORO_VFX_WORLD_TEST_INTERNALS}")
configure_file(
        "${PROJECT_SOURCE_DIR}/src/runtime/vfx/api/VfxWorldCoordinates.h"
        "${HORO_VFX_WORLD_TEST_INTERNALS}/VfxWorldCoordinates.h"
        COPYONLY
)
target_include_directories(HoroVfxApiTests PRIVATE "${HORO_VFX_WORLD_TEST_INTERNALS}")
target_include_directories(HoroVfxApiTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(HoroVfxApiTests PRIVATE HORO_VFX_CPU_BASELINE_PATH="${PROJECT_SOURCE_DIR}/tests/fixtures/vfx/cpu_simulation_baseline.json")
target_link_libraries(HoroVfxApiTests PRIVATE HoroEngine::VfxApi nlohmann_json::nlohmann_json)
add_library(HoroVfxSpawnRequestPublicHeaderConsumer OBJECT
        public_headers/VfxSpawnRequestConsumer.cpp
        public_headers/VfxSpawnPreparationConsumer.cpp)
target_compile_features(HoroVfxSpawnRequestPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroVfxSpawnRequestPublicHeaderConsumer PRIVATE HoroEngine::VfxApi)
add_dependencies(HoroVfxApiTests HoroVfxSpawnRequestPublicHeaderConsumer)
horo_register_catch_test(HoroVfxApiTests LABELS "unit;vfx;headless")

add_library(HoroGameplayVfxPublicHeaderConsumer OBJECT
        public_headers/GameplayVfxBindingTableConsumer.cpp
        public_headers/GameplayVfxContextConsumer.cpp)
target_compile_features(HoroGameplayVfxPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroGameplayVfxPublicHeaderConsumer PRIVATE HoroEngine::GameplayVfxIntegration)
add_executable(HoroGameplayVfxCodecTests unit/gameplay/GameplayVfxBindingCodecTests.cpp)
target_compile_features(HoroGameplayVfxCodecTests PRIVATE cxx_std_20)
target_include_directories(HoroGameplayVfxCodecTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroGameplayVfxCodecTests PRIVATE HoroEngine::GameplayVfxIntegration nlohmann_json::nlohmann_json)
add_dependencies(HoroGameplayVfxCodecTests HoroGameplayVfxPublicHeaderConsumer)
horo_register_catch_test(HoroGameplayVfxCodecTests LABELS "unit;gameplay;vfx;codec;headless")
add_executable(HoroGameplayVfxContextTests
        unit/gameplay/GameplayVfxContextTests.cpp
        support/AllocationProbe.cpp)
target_compile_features(HoroGameplayVfxContextTests PRIVATE cxx_std_20)
target_include_directories(HoroGameplayVfxContextTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroGameplayVfxContextTests PRIVATE HoroEngine::GameplayVfxIntegration HoroGameplayVfxHostInternal)
add_dependencies(HoroGameplayVfxContextTests HoroGameplayVfxPublicHeaderConsumer)
horo_register_catch_test(HoroGameplayVfxContextTests LABELS "unit;gameplay;vfx;context;headless")
add_library(HoroGameplayVfxScenePublicHeaderConsumer OBJECT public_headers/GameplayVfxSceneConsumer.cpp)
target_compile_features(HoroGameplayVfxScenePublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroGameplayVfxScenePublicHeaderConsumer PRIVATE HoroEngine::GameplayVfxSceneIntegration)
add_library(HoroCinematicVfxPublicHeaderConsumer OBJECT public_headers/CinematicVfxEventAdapterConsumer.cpp)
target_compile_features(HoroCinematicVfxPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroCinematicVfxPublicHeaderConsumer PRIVATE HoroEngine::CinematicVfxBridge)
add_executable(HoroCinematicVfxIntegrationTests
        unit/runtime/cinematic/CinematicVfxIntegrationTests.cpp
        support/AllocationProbe.cpp)
target_compile_features(HoroCinematicVfxIntegrationTests PRIVATE cxx_std_20)
target_include_directories(HoroCinematicVfxIntegrationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroCinematicVfxIntegrationTests PRIVATE
        HoroEngine::CinematicVfxBridge HoroEngine::CinematicScriptBridge
        HoroEngine::GameplayVfxSceneIntegration HoroGameplayVfxHostInternal)
add_dependencies(HoroCinematicVfxIntegrationTests HoroGameplayVfxScenePublicHeaderConsumer HoroCinematicVfxPublicHeaderConsumer)
horo_register_catch_test(HoroCinematicVfxIntegrationTests LABELS "unit;integration;cinematic;gameplay;vfx;headless")

add_executable(HoroGameplayVfxSourceSealTests
        unit/gameplay/GameplayVfxSourceSealTests.cpp support/AllocationProbe.cpp)
target_compile_features(HoroGameplayVfxSourceSealTests PRIVATE cxx_std_20)
target_include_directories(HoroGameplayVfxSourceSealTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroGameplayVfxSourceSealTests PRIVATE HoroEngine::GameplayVfxIntegration HoroGameplayVfxHostInternal)
horo_register_catch_test(HoroGameplayVfxSourceSealTests LABELS "unit;gameplay;vfx;headless")

add_executable(HoroGameplayVfxPipelineTests integration/gameplay/GameplayVfxPipelineTests.cpp)
target_compile_features(HoroGameplayVfxPipelineTests PRIVATE cxx_std_20)
target_include_directories(HoroGameplayVfxPipelineTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/helpers)
set(HORO_GAMEPLAY_VFX_LUA_TEST_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/gameplay_vfx_lua_test_headers")
file(MAKE_DIRECTORY "${HORO_GAMEPLAY_VFX_LUA_TEST_HEADERS}")
configure_file("${PROJECT_SOURCE_DIR}/src/gameplay/lua/LuaVfxBinding.h"
        "${HORO_GAMEPLAY_VFX_LUA_TEST_HEADERS}/LuaVfxBinding.h" COPYONLY)
add_library(HoroGameplayVfxLuaTestInternal INTERFACE)
target_include_directories(HoroGameplayVfxLuaTestInternal INTERFACE "${HORO_GAMEPLAY_VFX_LUA_TEST_HEADERS}")
target_link_libraries(HoroGameplayVfxLuaTestInternal INTERFACE HoroEngine::GameplayLua HoroThirdParty::Lua)
target_link_libraries(HoroGameplayVfxPipelineTests PRIVATE
        HoroEngine::GameplayRuntime HoroEngine::GameplayLua HoroEngine::GameplayVfxSceneIntegration
        HoroGameplayVfxLuaTestInternal)
horo_register_catch_test(HoroGameplayVfxPipelineTests LABELS "integration;gameplay;vfx;headless")

add_executable(HoroGameplayVfxHostCommitTests integration/gameplay/GameplayVfxHostCommitTests.cpp)
target_compile_features(HoroGameplayVfxHostCommitTests PRIVATE cxx_std_20)
target_include_directories(HoroGameplayVfxHostCommitTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/helpers)
target_link_libraries(HoroGameplayVfxHostCommitTests PRIVATE HoroNetworkProductHost HoroEngine::GameplayVfxSceneIntegration)
horo_register_catch_test(HoroGameplayVfxHostCommitTests LABELS "integration;gameplay;vfx;headless")

if(HORO_BUILD_PHYSICS_NATIVE)
    # This genuine project-cook fixture consumes one target-private Assets contract.
    # Stage that exact header rather than introducing another source-directory include.
    set(HORO_GAMEPLAY_VFX_COOK_TEST_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/gameplay_vfx_cook_test_headers")
    file(MAKE_DIRECTORY "${HORO_GAMEPLAY_VFX_COOK_TEST_HEADERS}")
    configure_file("${PROJECT_SOURCE_DIR}/src/runtime/assets/cooker/builtin/HeadlessMeshCooker.h"
            "${HORO_GAMEPLAY_VFX_COOK_TEST_HEADERS}/HeadlessMeshCooker.h" COPYONLY)
    add_library(HoroGameplayVfxCookTestInternal INTERFACE)
    target_include_directories(HoroGameplayVfxCookTestInternal INTERFACE "${HORO_GAMEPLAY_VFX_COOK_TEST_HEADERS}")
    target_link_libraries(HoroGameplayVfxCookTestInternal INTERFACE HoroEngine::Assets)
    add_executable(HoroGameplayVfxConfiguredHostTests integration/gameplay/GameplayVfxConfiguredHostTests.cpp)
    target_compile_features(HoroGameplayVfxConfiguredHostTests PRIVATE cxx_std_20)
    target_compile_definitions(HoroGameplayVfxConfiguredHostTests PRIVATE HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>)
    target_include_directories(HoroGameplayVfxConfiguredHostTests PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/unit/application ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroGameplayVfxConfiguredHostTests PRIVATE
            HoroNetworkProductHost HoroEngine::GameplayVfxSceneIntegration HoroEngine::ProjectSurfaceSettings
            HoroEngine::PhysicsTriggerVolumeHost HoroEngine::Platform HoroEngine::PlatformImmutableFileStorage
        HoroGameplayVfxCookTestInternal
            nlohmann_json::nlohmann_json miniz)
    horo_register_catch_test(HoroGameplayVfxConfiguredHostTests LABELS "integration;gameplay;vfx;headless;native-physics")
endif()

add_test(NAME HoroGameplayVfxSdkContract COMMAND "${CMAKE_COMMAND}"
    "-DSDK_DIR=${HORO_GAMEPLAY_SDK_PACKAGE_DIR}"
    "-DFIXTURE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/gameplay-vfx-sdk"
    "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/gameplay-vfx-sdk-contract"
    "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}" "-DBUILD_CONFIG=$<CONFIG>" "-DGENERATOR=${CMAKE_GENERATOR}"
    "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}" "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
    "-DCMAKE_LINKER=${CMAKE_LINKER}" "-DCMAKE_CXX_FLAGS=${CMAKE_CXX_FLAGS}" "-DCMAKE_CXX_FLAGS_DEBUG=${CMAKE_CXX_FLAGS_DEBUG}"
    "-DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}" "-DCMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}"
    "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/GameplayVfxSdkContract.cmake")
set_tests_properties(HoroGameplayVfxSdkContract PROPERTIES LABELS "architecture;gameplay;vfx;sdk;headless" TIMEOUT 240)

add_executable(HoroVfxRenderExtractionTests
        support/AllocationProbe.cpp
        unit/runtime/vfx/VfxRenderExtractionTests.cpp
        unit/runtime/vfx/VfxSchedulingTests.cpp
        unit/runtime/vfx/VfxDrawDataTests.cpp
        unit/runtime/vfx/VfxShaderParametersTests.cpp
)
target_compile_features(HoroVfxRenderExtractionTests PRIVATE cxx_std_20)
target_include_directories(HoroVfxRenderExtractionTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroVfxRenderExtractionTests PRIVATE HoroEngine::VfxApi HoroEngine::RuntimeScene HoroEngine::RenderFrontend HoroEngine::RenderNull)
horo_register_catch_test(HoroVfxRenderExtractionTests LABELS "unit;vfx;renderer;headless")

add_executable(HoroVfxCpuSimulationBenchmark EXCLUDE_FROM_ALL benchmarks/vfx/CpuSimulationBenchmark.cpp)
target_compile_features(HoroVfxCpuSimulationBenchmark PRIVATE cxx_std_20)
target_include_directories(HoroVfxCpuSimulationBenchmark PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroVfxCpuSimulationBenchmark PRIVATE HoroEngine::VfxApi)

add_executable(HoroCpuForceBenchmark EXCLUDE_FROM_ALL benchmarks/vfx/CpuForceBenchmark.cpp)
target_compile_features(HoroCpuForceBenchmark PRIVATE cxx_std_20)
target_link_libraries(HoroCpuForceBenchmark PRIVATE HoroEngine::VfxApi)

add_executable(HoroDestructionApiTests
        support/AllocationProbe.cpp
        unit/runtime/destruction/DestructibleDescriptorTests.cpp
        unit/runtime/destruction/DestructionCommandTests.cpp
        unit/runtime/destruction/DestructionCompositionTests.cpp
        unit/runtime/destruction/DestructionIdentityTests.cpp
        unit/runtime/destruction/DestructionRegistryTests.cpp
        unit/runtime/destruction/DestructionStateMachineTests.cpp
)
target_compile_features(HoroDestructionApiTests PRIVATE cxx_std_20)
target_link_libraries(HoroDestructionApiTests PRIVATE HoroEngine::DestructionApi)
target_include_directories(HoroDestructionApiTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
horo_register_catch_test(HoroDestructionApiTests LABELS "unit;destruction;headless")

add_executable(HoroPreFracturedImportTests
        unit/runtime/destruction/PreFracturedImportTests.cpp
        unit/runtime/destruction/PreFracturedIntersectionTests.cpp
)
target_compile_features(HoroPreFracturedImportTests PRIVATE cxx_std_20)
target_link_libraries(HoroPreFracturedImportTests PRIVATE HoroEngine::DestructionCook)
target_include_directories(HoroPreFracturedImportTests PRIVATE ${PROJECT_SOURCE_DIR}/src/runtime/destruction/cook)
target_compile_definitions(HoroPreFracturedImportTests PRIVATE HORO_UFBX_TEST_DATA_DIR="${ufbx_SOURCE_DIR}/data")
horo_register_catch_test(HoroPreFracturedImportTests LABELS "unit;destruction;headless")
add_executable(HoroDestructionRuntimeTests
        unit/runtime/destruction/DestructionDamageRuntimeTests.cpp
        unit/runtime/destruction/DestructionEventStreamTests.cpp
)
target_compile_features(HoroDestructionRuntimeTests PRIVATE cxx_std_20)
target_link_libraries(HoroDestructionRuntimeTests PRIVATE HoroEngine::DestructionRuntime)
horo_register_catch_test(HoroDestructionRuntimeTests LABELS "unit;destruction;headless")

add_executable(HoroDestructionApplicationTests unit/application/destruction/DestructionEventDispatcherTests.cpp)
target_compile_features(HoroDestructionApplicationTests PRIVATE cxx_std_20)
target_link_libraries(HoroDestructionApplicationTests PRIVATE HoroEngine::DestructionApplication)
horo_register_catch_test(HoroDestructionApplicationTests LABELS "unit;destruction;headless")

add_executable(HoroOfflineVoronoiTests unit/runtime/destruction/OfflineVoronoiTests.cpp)
target_compile_features(HoroOfflineVoronoiTests PRIVATE cxx_std_20)
target_link_libraries(HoroOfflineVoronoiTests PRIVATE HoroEngine::DestructionPhysicsCook)
horo_register_catch_test(HoroOfflineVoronoiTests LABELS "unit;destruction;headless")

add_executable(HoroChunkMeshCookTests unit/runtime/destruction/ChunkMeshCookTests.cpp unit/runtime/destruction/ChunkCollisionCookTests.cpp)
target_compile_features(HoroChunkMeshCookTests PRIVATE cxx_std_20)
target_link_libraries(HoroChunkMeshCookTests PRIVATE HoroEngine::DestructionPhysicsCook)
horo_register_catch_test(HoroChunkMeshCookTests LABELS "unit;destruction;headless")

add_executable(HoroDestructionSaveTests unit/runtime/destruction/DestructionSaveTests.cpp)
target_compile_features(HoroDestructionSaveTests PRIVATE cxx_std_20)
target_include_directories(HoroDestructionSaveTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroDestructionSaveTests PRIVATE HoroEngine::DestructionSaveIntegration)
horo_register_catch_test(HoroDestructionSaveTests LABELS "unit;destruction;save;headless;ci-windows;sonar-coverage")
add_executable(HoroDestructionSavePublicConsumer support/DestructionSavePublicConsumer.cpp)
target_compile_features(HoroDestructionSavePublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroDestructionSavePublicConsumer PRIVATE HoroEngine::DestructionSaveIntegration)
add_test(NAME HoroDestructionSavePublicConsumer COMMAND HoroDestructionSavePublicConsumer)
set_tests_properties(HoroDestructionSavePublicConsumer PROPERTIES LABELS "unit;destruction;save;headless;public_headers;ci-windows")

add_executable(HoroDestructionReplicationTests
        unit/runtime/destruction/DestructionReplicationTests.cpp
)
target_compile_features(HoroDestructionReplicationTests PRIVATE cxx_std_20)
target_link_libraries(HoroDestructionReplicationTests PRIVATE HoroEngine::DestructionReplication)
horo_register_catch_test(HoroDestructionReplicationTests LABELS "unit;destruction;network;headless;ci-windows")

add_executable(HoroFractureDocumentTests
        unit/editor/fracture/FractureAssetDocumentTests.cpp
        unit/editor/fracture/FractureSourceCodecTests.cpp
)
target_compile_features(HoroFractureDocumentTests PRIVATE cxx_std_20)
target_link_libraries(HoroFractureDocumentTests PRIVATE HoroEngine::FractureDocument)
horo_register_catch_test(HoroFractureDocumentTests LABELS "unit;editor;destruction;headless")
target_sources(HoroFractureDocumentPublicHeaderConsumer PRIVATE support/FractureDocumentPublicHeaderConsumer.cpp)

add_executable(HoroCinematicModelTests
        support/AllocationProbe.cpp
        unit/runtime/cinematic/CurveSamplingTests.cpp
        unit/runtime/cinematic/CinematicIdentityTests.cpp
        unit/runtime/cinematic/PropertyTrackCoverageTests.cpp
        unit/runtime/cinematic/PropertyTrackTests.cpp
        unit/runtime/cinematic/SequenceAssetTests.cpp
        unit/runtime/cinematic/TransformTrackTests.cpp
)
target_compile_features(HoroCinematicModelTests PRIVATE cxx_std_20)
target_include_directories(HoroCinematicModelTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroCinematicModelTests PRIVATE HoroEngine::CinematicModel)
horo_register_catch_test(HoroCinematicModelTests LABELS "unit;cinematic;headless")
add_executable(HoroCinematicRuntimeTests
        support/AllocationProbe.cpp
        unit/runtime/cinematic/SequenceEvaluationTests.cpp
        unit/runtime/cinematic/SequencePlayerTests.cpp
        unit/runtime/cinematic/SequencePlaybackRuntimeCoverageTests.cpp
        unit/runtime/cinematic/SequencePlaybackRuntimeTests.cpp
        unit/runtime/cinematic/SequencePlaybackCoordinationTests.cpp
        unit/runtime/cinematic/SequencePlaybackLifecycleTests.cpp
        unit/runtime/cinematic/EventTrackDispatchTests.cpp
        unit/runtime/cinematic/EventTrackNativeIntegrationTests.cpp
)
target_compile_features(HoroCinematicRuntimeTests PRIVATE cxx_std_20)
target_include_directories(HoroCinematicRuntimeTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroCinematicRuntimeTests PRIVATE HoroEngine::CinematicRuntime HoroEngine::CinematicScriptBridge)
horo_register_catch_test(HoroCinematicRuntimeTests LABELS "unit;cinematic;headless")
add_executable(HoroCinematicEventPublicHeaderConsumer support/CinematicEventPublicHeaderConsumer.cpp)
target_compile_features(HoroCinematicEventPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroCinematicEventPublicHeaderConsumer PRIVATE HoroEngine::CinematicScriptBridge)
add_test(NAME HoroCinematicEventPublicHeaderConsumer COMMAND HoroCinematicEventPublicHeaderConsumer)
add_executable(HoroCinematicPropertyIntegrationTests
        support/AllocationProbe.cpp
        unit/runtime/cinematic/PropertyTrackIntegrationTests.cpp
)
target_compile_features(HoroCinematicPropertyIntegrationTests PRIVATE cxx_std_20)
target_include_directories(HoroCinematicPropertyIntegrationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroCinematicPropertyIntegrationTests PRIVATE HoroEngine::EditorServices)
horo_register_catch_test(HoroCinematicPropertyIntegrationTests LABELS "unit;cinematic;editor;headless")
add_executable(HoroCameraCutRuntimeTests
        support/AllocationProbe.cpp
        unit/runtime/cinematic/CameraCutRuntimeTests.cpp
        unit/runtime/cinematic/CameraTransitionRuntimeTests.cpp
)
target_compile_features(HoroCameraCutRuntimeTests PRIVATE cxx_std_20)
target_include_directories(HoroCameraCutRuntimeTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroCameraCutRuntimeTests PRIVATE HoroEngine::CinematicCameraRuntime HoroEngine::SceneRenderExtraction)
horo_register_catch_test(HoroCameraCutRuntimeTests LABELS "unit;cinematic;camera;headless")
add_executable(HoroCameraCutPublicHeaderConsumer support/CameraCutPublicHeaderConsumer.cpp)
target_compile_features(HoroCameraCutPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroCameraCutPublicHeaderConsumer PRIVATE HoroEngine::CinematicCameraRuntime)
add_test(NAME HoroCameraCutPublicHeaderConsumer COMMAND HoroCameraCutPublicHeaderConsumer)
set_tests_properties(HoroCameraCutPublicHeaderConsumer PROPERTIES LABELS "cinematic;camera;headless")

add_executable(HoroCinematicCurveSamplingBenchmark EXCLUDE_FROM_ALL
        benchmarks/cinematic/CurveSamplingBenchmark.cpp
)
target_compile_features(HoroCinematicCurveSamplingBenchmark PRIVATE cxx_std_20)
target_link_libraries(HoroCinematicCurveSamplingBenchmark PRIVATE HoroEngine::CinematicModel)

add_executable(HoroNavigationTileDescriptorPublicConsumer support/NavigationTileDescriptorPublicConsumer.cpp)
target_link_libraries(HoroNavigationTileDescriptorPublicConsumer PRIVATE HoroEngine::NavigationApi)
add_test(NAME HoroNavigationTileDescriptorPublicConsumer COMMAND HoroNavigationTileDescriptorPublicConsumer)

add_executable(HoroNavMeshAssetPublicHeaderConsumer support/NavMeshAssetPublicHeaderConsumer.cpp)
target_compile_features(HoroNavMeshAssetPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroNavMeshAssetPublicHeaderConsumer PRIVATE HoroEngine::NavigationAssetSceneIntegration)
add_test(NAME HoroNavMeshAssetPublicHeaderConsumer COMMAND HoroNavMeshAssetPublicHeaderConsumer)
set_tests_properties(HoroNavMeshAssetPublicHeaderConsumer PROPERTIES LABELS "unit;navigation;headless;public_headers")

add_executable(HoroNavigationContentPublicConsumer support/NavigationContentPublicConsumer.cpp)
target_compile_features(HoroNavigationContentPublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroNavigationContentPublicConsumer PRIVATE HoroEngine::NavigationContentIntegration)
add_test(NAME HoroNavigationContentPublicConsumer COMMAND HoroNavigationContentPublicConsumer)
set_tests_properties(HoroNavigationContentPublicConsumer PROPERTIES LABELS "unit;navigation;headless;public_headers")

if(NOT HORO_BUILD_NAVIGATION_RECAST_DETOUR)
    add_executable(HoroNavigationPortableContentTests unit/application/navigation/NavigationPortableContentTests.cpp)
    target_compile_features(HoroNavigationPortableContentTests PRIVATE cxx_std_20)
    target_include_directories(HoroNavigationPortableContentTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroNavigationPortableContentTests PRIVATE HoroEngine::NavigationContentIntegration
            HoroEngine::NavigationRecastDetour HoroEngine::Platform HoroEngine::PlatformImmutableFileStorage
            HoroEngine::AudioCook HoroEngine::UpdateDownload miniz)
    horo_register_catch_test(HoroNavigationPortableContentTests LABELS "unit;navigation;headless;content;package;portable")
endif()

add_executable(HoroNavigationReleasePolicyTests unit/application/navigation/NavigationReleasePolicyTests.cpp)
target_compile_features(HoroNavigationReleasePolicyTests PRIVATE cxx_std_20)
target_include_directories(HoroNavigationReleasePolicyTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroNavigationReleasePolicyTests PRIVATE HoroEngine::NavigationContentIntegration HoroEngine::Platform HoroEngine::UpdateDownload nlohmann_json::nlohmann_json miniz)
horo_register_catch_test(HoroNavigationReleasePolicyTests LABELS "unit;navigation;headless;content;package")

add_executable(HoroNavigationApiTests
        support/navigation/DeterministicNavigationProvider.cpp
        unit/runtime/navigation/NavMeshDataTests.cpp
        unit/runtime/navigation/NavigationAreaRegistryTests.cpp
        unit/runtime/navigation/NavigationAgentProfileTests.cpp
        unit/runtime/navigation/NavigationBakeInputTests.cpp
        unit/runtime/navigation/NavigationBakeScopeTests.cpp
        unit/runtime/navigation/NavigationBakeEmptyInputTests.cpp
        unit/runtime/navigation/NavigationTileDependenciesTests.cpp
        unit/runtime/navigation/NavigationCapabilitiesTests.cpp
        unit/runtime/navigation/NavigationIdentityTests.cpp
        unit/runtime/navigation/NavigationLinkValidationTests.cpp
        unit/runtime/navigation/NavigationLinkValidationGenerationTests.cpp
        unit/runtime/navigation/NavigationOutcomesTests.cpp
        unit/runtime/navigation/NavigationProjectProfileTests.cpp
        unit/runtime/navigation/NavigationProviderTests.cpp
        unit/runtime/navigation/NavigationSourceGeometryTests.cpp
        unit/runtime/navigation/NavigationDataSerializationTests.cpp
        unit/runtime/navigation/NavigationDefinitionTests.cpp
)
target_compile_features(HoroNavigationApiTests PRIVATE cxx_std_20)
target_include_directories(HoroNavigationApiTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroNavigationApiTests PRIVATE HoroEngine::NavigationApi HoroEngine::NavigationNull)
horo_register_catch_test(HoroNavigationApiTests LABELS "unit;navigation;headless")

add_executable(HoroNavigationDataQualificationTests
        unit/runtime/navigation/NavigationDataQualificationTests.cpp
        unit/runtime/navigation/NavigationPrefabDataQualificationTests.cpp
        support/AllocationProbe.cpp)
target_compile_features(HoroNavigationDataQualificationTests PRIVATE cxx_std_20)
target_compile_definitions(HoroNavigationDataQualificationTests PRIVATE
        HORO_QUALIFICATION_BUILD_TYPE="$<CONFIG>"
        HORO_QUALIFICATION_PLATFORM="${CMAKE_SYSTEM_NAME}/${CMAKE_SYSTEM_PROCESSOR}")
target_include_directories(HoroNavigationDataQualificationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroNavigationDataQualificationTests PRIVATE HoroEngine::NavigationApi HoroEngine::PrefabSceneExpansion)
horo_register_catch_test(HoroNavigationDataQualificationTests LABELS "unit;navigation;headless;qualification")

add_executable(HoroNavigationRuntimeTests
        support/AllocationProbe.cpp
        unit/runtime/navigation/NavigationBakeJobsTests.cpp
        unit/runtime/navigation/NavigationBakeValidationJobsTests.cpp
        unit/runtime/navigation/NavigationCrowdOverloadTests.cpp
        unit/runtime/navigation/NavigationCrowdRelevanceTests.cpp
        unit/runtime/navigation/NavigationCrowdSnapshotTests.cpp
        unit/runtime/navigation/NavigationDynamicRegistryTests.cpp
        unit/runtime/navigation/NavigationObstacleOverlayTests.cpp
        unit/runtime/navigation/NavigationAgentRegistryTests.cpp
        unit/runtime/navigation/NavigationMovementTests.cpp
        unit/runtime/navigation/NavigationVelocityPipelineTests.cpp
        unit/runtime/navigation/NavigationPathPolicyTests.cpp
        unit/runtime/navigation/NavigationFoundationQualificationTests.cpp
        unit/runtime/navigation/NavigationCoordinatorTests.cpp
        unit/runtime/navigation/NavigationCoordinatorOwnerBudgetTests.cpp
        unit/runtime/navigation/NavigationRuntimeQueuesTests.cpp
        unit/runtime/navigation/NavigationRuntimeRebuildJobsTests.cpp
        unit/runtime/navigation/NavigationWorldLifecycleTests.cpp
)
target_compile_features(HoroNavigationRuntimeTests PRIVATE cxx_std_20)
target_include_directories(HoroNavigationRuntimeTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroNavigationRuntimeTests PRIVATE HoroEngine::NavigationRuntime HoroEngine::NavigationCrowdDeterministic)
horo_register_catch_test(HoroNavigationRuntimeTests LABELS "unit;navigation;headless;lifecycle")

add_executable(HoroNavigationTraversalReservationsTests unit/runtime/navigation/NavigationTraversalReservationsTests.cpp)
target_include_directories(HoroNavigationTraversalReservationsTests PRIVATE
        "${PROJECT_SOURCE_DIR}/src/runtime/navigation/runtime"
        "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(HoroNavigationTraversalReservationsTests PRIVATE HoroEngine::NavigationRuntime)
horo_register_catch_test(HoroNavigationTraversalReservationsTests LABELS "unit;navigation;headless;lifecycle")

# Dedicated non-installed white-box test boundary for the private transport primitive.
add_executable(HoroNavigationTransportReservationTests unit/runtime/navigation/NavigationTransportReservationTests.cpp)
target_include_directories(HoroNavigationTransportReservationTests PRIVATE
        "${PROJECT_SOURCE_DIR}/src/runtime/navigation/runtime"
        "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(HoroNavigationTransportReservationTests PRIVATE HoroEngine::NavigationRuntime)
horo_register_catch_test(HoroNavigationTransportReservationTests LABELS "unit;navigation;headless;concurrency;ci-windows")

add_executable(HoroNavigationCharacterAdapterTests unit/runtime/navigation/NavigationCharacterAdapterTests.cpp)
target_include_directories(HoroNavigationCharacterAdapterTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/support"
        "${PROJECT_SOURCE_DIR}/src/physics")
target_link_libraries(HoroNavigationCharacterAdapterTests PRIVATE HoroEngine::NavigationCharacterIntegration)
horo_register_catch_test(HoroNavigationCharacterAdapterTests LABELS "unit;navigation;character;headless;ci-navigation")

# This target remains discoverable in omitted-provider compositions, but actual
# movement qualification is compiled only when both real native providers exist.
add_executable(HoroNavigationRuntimeQualificationTests
        integration/navigation/NavigationRuntimeQualificationAvailabilityTests.cpp
        support/AllocationProbe.cpp)
target_compile_features(HoroNavigationRuntimeQualificationTests PRIVATE cxx_std_20)
target_include_directories(HoroNavigationRuntimeQualificationTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_compile_definitions(HoroNavigationRuntimeQualificationTests PRIVATE
        HORO_QUALIFICATION_NAV_NATIVE=$<BOOL:${HORO_BUILD_NAVIGATION_RECAST_DETOUR}>
        HORO_QUALIFICATION_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>
        HORO_QUALIFICATION_BUILD_TYPE="$<CONFIG>"
        HORO_QUALIFICATION_PLATFORM="${CMAKE_SYSTEM_NAME}/${CMAKE_SYSTEM_PROCESSOR}"
        HORO_QUALIFICATION_COMPILER="${CMAKE_CXX_COMPILER_ID}/${CMAKE_CXX_COMPILER_VERSION}")
target_link_libraries(HoroNavigationRuntimeQualificationTests PRIVATE
        HoroEngine::NavigationCharacterIntegration HoroEngine::NavigationRecastDetour
        HoroEngine::NavigationCrowdDetour HoroEngine::Physics)
if(HORO_BUILD_NAVIGATION_RECAST_DETOUR AND HORO_BUILD_PHYSICS_NATIVE)
    target_include_directories(HoroNavigationRuntimeQualificationTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/ai")
    target_link_libraries(HoroNavigationRuntimeQualificationTests PRIVATE HoroSceneAiNavigationMotionInternal
            HoroEngine::GameplayNavigationIntegration HoroEngine::NavigationCrowdDeterministic)
    target_sources(HoroNavigationRuntimeQualificationTests PRIVATE
            integration/navigation/AINavigationCharacterQualificationTests.cpp
            integration/navigation/NavigationCrowdCharacterQualificationTests.cpp
            integration/navigation/NavigationCrowdScaleQualificationTests.cpp
            integration/navigation/NavigationRuntimeQualificationTests.cpp
            integration/navigation/NavigationRuntimePressureQualificationTests.cpp)
    set_property(SOURCE integration/navigation/NavigationCrowdScaleQualificationTests.cpp APPEND PROPERTY
            INCLUDE_DIRECTORIES "${HORO_RECAST_NAVIGATION_SOURCE_DIR}/Detour/Include")
endif()
horo_register_catch_test(HoroNavigationRuntimeQualificationTests LABELS "integration;navigation;character;headless;qualification;ci-navigation")

add_executable(HoroNavigationCharacterAdapterPublicConsumer support/NavigationCharacterAdapterPublicConsumer.cpp)
target_link_libraries(HoroNavigationCharacterAdapterPublicConsumer PRIVATE HoroEngine::NavigationCharacterIntegration)
add_test(NAME HoroNavigationCharacterAdapterPublicConsumer COMMAND HoroNavigationCharacterAdapterPublicConsumer)

add_executable(HoroNavigationCoordinatorPublicConsumer support/NavigationCoordinatorPublicConsumer.cpp)
target_link_libraries(HoroNavigationCoordinatorPublicConsumer PRIVATE HoroEngine::NavigationRuntime HoroEngine::NavigationCrowdDeterministic)
add_test(NAME HoroNavigationCoordinatorPublicConsumer COMMAND HoroNavigationCoordinatorPublicConsumer)

add_executable(HoroNavigationSceneAgentLifecyclePublicConsumer support/NavigationSceneAgentLifecyclePublicConsumer.cpp)
target_link_libraries(HoroNavigationSceneAgentLifecyclePublicConsumer PRIVATE HoroEngine::NavigationSceneIntegration)
add_test(NAME HoroNavigationSceneAgentLifecyclePublicConsumer COMMAND HoroNavigationSceneAgentLifecyclePublicConsumer)

if(TARGET HoroProjectNavigationLinkClearanceInternal)
    add_executable(HoroNavigationPhysicsClearanceTests unit/application/navigation/NavigationPhysicsClearanceTests.cpp)
    target_compile_features(HoroNavigationPhysicsClearanceTests PRIVATE cxx_std_20)
    target_include_directories(HoroNavigationPhysicsClearanceTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_compile_definitions(HoroNavigationPhysicsClearanceTests PRIVATE HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>)
    target_link_libraries(HoroNavigationPhysicsClearanceTests PRIVATE HoroProjectNavigationLinkClearanceInternal)
    horo_register_catch_test(HoroNavigationPhysicsClearanceTests LABELS "unit;navigation;physics;headless")
endif()

add_executable(HoroNavigationBakeDiagnosticsPublicConsumer support/NavigationBakeDiagnosticsPublicConsumer.cpp)
target_link_libraries(HoroNavigationBakeDiagnosticsPublicConsumer PRIVATE HoroEngine::NavigationBakeService)
add_test(NAME HoroNavigationBakeDiagnosticsPublicConsumer COMMAND HoroNavigationBakeDiagnosticsPublicConsumer)

if(HORO_BUILD_NAVIGATION_RECAST_DETOUR)
    add_executable(HoroNavigationBakeServiceTests unit/runtime/navigation/NavigationBakeServiceTests.cpp
            unit/application/navigation/NavigationBakeSelectionTests.cpp
            unit/application/navigation/NavigationBakeValidationTests.cpp
            unit/application/navigation/NavigationBakeEmptyClosureTests.cpp
            unit/application/navigation/NavigationBakeScopedSelectionTests.cpp
            unit/application/navigation/NavigationBakeEmptySelectionTests.cpp
            unit/runtime/navigation/NavigationBakeQualificationTests.cpp
            unit/runtime/navigation/NavigationBakeDiagnosticsTests.cpp
            unit/runtime/navigation/NavigationBakeDiagnosticRecoveryTests.cpp
            unit/application/navigation/NavigationBakePublicationTests.cpp)
    target_compile_features(HoroNavigationBakeServiceTests PRIVATE cxx_std_20)
    target_include_directories(HoroNavigationBakeServiceTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroNavigationBakeServiceTests PRIVATE HoroEngine::NavigationBakeService HoroEngine::NavigationRecastDetour)
    horo_register_catch_test(HoroNavigationBakeServiceTests LABELS "unit;navigation;headless;cook")
    add_executable(HoroNavigationRecastDetourTests
            unit/runtime/navigation/NavigationCoordinatorProviderTests.cpp
            unit/runtime/navigation/RecastDetourProviderTests.cpp
            unit/runtime/navigation/RecastDetourLinkValidationTests.cpp
            unit/runtime/navigation/RecastDetourProviderPathTests.cpp
            unit/runtime/navigation/RecastDetourRuntimeRebuildTests.cpp
            unit/runtime/navigation/RecastDetourMeshBuilderTests.cpp
    )
    target_compile_features(HoroNavigationRecastDetourTests PRIVATE cxx_std_20)
    target_include_directories(HoroNavigationRecastDetourTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroNavigationRecastDetourTests PRIVATE HoroEngine::NavigationRecastDetour HoroEngine::NavigationRuntime)
    horo_register_catch_test(HoroNavigationRecastDetourTests LABELS "unit;navigation;headless;provider")
    add_executable(HoroNavigationSceneAgentLifecycleTests
            support/AllocationProbe.cpp
            unit/runtime/navigation/NavigationSceneAgentAvoidanceLifecycleTests.cpp
            unit/runtime/navigation/NavigationSceneAgentLifecycleTests.cpp)
    target_compile_features(HoroNavigationSceneAgentLifecycleTests PRIVATE cxx_std_20)
    target_include_directories(HoroNavigationSceneAgentLifecycleTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroNavigationSceneAgentLifecycleTests PRIVATE
            HoroEngine::NavigationSceneIntegration HoroEngine::NavigationRecastDetour HoroEngine::NavigationCrowdDetour)
    horo_register_catch_test(HoroNavigationSceneAgentLifecycleTests LABELS "unit;navigation;headless;scene;lifecycle;provider")
    add_executable(HoroNavigationBakeAdapterTests unit/application/navigation/NavigationBakeAdapterTests.cpp)
    target_compile_features(HoroNavigationBakeAdapterTests PRIVATE cxx_std_20)
    target_include_directories(HoroNavigationBakeAdapterTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroNavigationBakeAdapterTests PRIVATE Catch2::Catch2WithMain
            HoroEngine::NavigationBakeAutomation HoroEngine::NavigationRecastDetour HoroEngine::PlatformProjectReadFiles
            HoroEngine::CliNavigationAdapters HoroEngine::McpNavigationAdapters)
    horo_register_catch_test(HoroNavigationBakeAdapterTests LABELS "unit;navigation;headless;ci-windows;sonar-coverage;native")

    add_executable(HoroNavigationNativeCliTests unit/application/navigation/NavigationNativeCliTests.cpp)
    target_compile_features(HoroNavigationNativeCliTests PRIVATE cxx_std_20)
    target_include_directories(HoroNavigationNativeCliTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroNavigationNativeCliTests PRIVATE HoroEngine::NavigationBakeAutomation HoroEngine::Platform HoroEngine::PlatformProjectReadFiles nlohmann_json::nlohmann_json)
    file(TO_CMAKE_PATH "${Python3_EXECUTABLE}" HORO_NAVIGATION_MCP_PYTHON_EXECUTABLE)
    target_compile_definitions(HoroNavigationNativeCliTests PRIVATE
            HORO_TEST_ENGINE_EXECUTABLE="$<TARGET_FILE:horo-engine>"
            HORO_TEST_PYTHON_EXECUTABLE="${HORO_NAVIGATION_MCP_PYTHON_EXECUTABLE}"
            HORO_TEST_NAVIGATION_MCP_SCRIPT="${PROJECT_SOURCE_DIR}/tests/integration/cli_navigation_mcp_contract.py")
    add_dependencies(HoroNavigationNativeCliTests horo-engine)
    horo_register_catch_test(HoroNavigationNativeCliTests LABELS "unit;navigation;cli;integration;headless;ci-windows;sonar-coverage")

    add_executable(HoroEditorNavigationBakeHostTests
            unit/editor/NavigationBakeWorkspaceTests.cpp
            unit/editor/NavigationViewportSnapshotTests.cpp
            "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/EditorNavigationBakeHost.cpp")
    target_compile_features(HoroEditorNavigationBakeHostTests PRIVATE cxx_std_20)
    target_include_directories(HoroEditorNavigationBakeHostTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support
            "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app")
    target_link_libraries(HoroEditorNavigationBakeHostTests PRIVATE Catch2::Catch2WithMain HoroEngine::EditorServices
            HoroNativeNavigationBakeHost HoroEngine::NavigationRecastDetour HoroEngine::PlatformProjectIo
            HoroEngine::PlatformProjectReadFiles)
    horo_register_catch_test(HoroEditorNavigationBakeHostTests LABELS "unit;editor;navigation;headless;ci-windows;sonar-coverage;native")

    add_executable(HoroNavigationBakeApplicationTests unit/application/navigation/NavigationBakeApplicationTests.cpp)
    target_compile_features(HoroNavigationBakeApplicationTests PRIVATE cxx_std_20)
    target_include_directories(HoroNavigationBakeApplicationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroNavigationBakeApplicationTests PRIVATE Catch2::Catch2WithMain
            HoroEngine::NavigationBakeAutomation HoroEngine::NavigationRecastDetour HoroEngine::PlatformProjectReadFiles)
    horo_register_catch_test(HoroNavigationBakeApplicationTests LABELS "unit;navigation;headless;ci-windows;sonar-coverage;native")

    add_executable(HoroNavigationProjectBakeInputNativeTests unit/application/navigation/NavigationProjectBakeInputNativeTests.cpp
        unit/application/navigation/NavigationProjectBakeSourceFenceTests.cpp)
    target_compile_features(HoroNavigationProjectBakeInputNativeTests PRIVATE cxx_std_20)
    target_include_directories(HoroNavigationProjectBakeInputNativeTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroNavigationProjectBakeInputNativeTests PRIVATE Catch2::Catch2WithMain
            HoroEngine::NavigationBakeAutomation HoroEngine::NavigationBakeService HoroEngine::NavigationAssetSceneIntegration
            HoroEngine::NavigationRecastDetour HoroEngine::PlatformProjectReadFiles)
    horo_register_catch_test(HoroNavigationProjectBakeInputNativeTests LABELS "unit;navigation;headless;ci-windows;sonar-coverage;native")

    add_executable(HoroNavigationNativeContentTests unit/application/navigation/NavigationNativeContentTests.cpp)
    target_compile_features(HoroNavigationNativeContentTests PRIVATE cxx_std_20)
    target_include_directories(HoroNavigationNativeContentTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroNavigationNativeContentTests PRIVATE HoroEngine::NavigationContentIntegration HoroEngine::NavigationBakeService
            HoroEngine::NavigationRecastDetour HoroEngine::Platform HoroEngine::AudioCook HoroEngine::UpdateDownload miniz)
    horo_register_catch_test(HoroNavigationNativeContentTests LABELS "unit;navigation;headless;content;package;native")

    add_executable(HoroNavigationAssetLoadingTests unit/runtime/navigation/NavMeshAssetLoadingTests.cpp
        unit/runtime/navigation/NavigationScopedAssetLoadingTests.cpp)
    target_compile_features(HoroNavigationAssetLoadingTests PRIVATE cxx_std_20)
    target_include_directories(HoroNavigationAssetLoadingTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroNavigationAssetLoadingTests PRIVATE HoroEngine::NavigationAssetSceneIntegration HoroEngine::NavigationBakeService HoroEngine::NavigationRecastDetour)
    horo_register_catch_test(HoroNavigationAssetLoadingTests LABELS "unit;navigation;headless;assets;lifecycle;provider")
    add_executable(HoroNavigationAssetDataQualificationTests
            unit/runtime/navigation/NavigationAssetDataQualificationTests.cpp
            support/AllocationProbe.cpp)
    target_compile_features(HoroNavigationAssetDataQualificationTests PRIVATE cxx_std_20)
    target_compile_definitions(HoroNavigationAssetDataQualificationTests PRIVATE
            HORO_QUALIFICATION_BUILD_TYPE="$<CONFIG>"
            HORO_QUALIFICATION_PLATFORM="${CMAKE_SYSTEM_NAME}/${CMAKE_SYSTEM_PROCESSOR}")
    target_include_directories(HoroNavigationAssetDataQualificationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroNavigationAssetDataQualificationTests PRIVATE HoroEngine::NavigationAssetSceneIntegration HoroEngine::NavigationRecastDetour)
    horo_register_catch_test(HoroNavigationAssetDataQualificationTests LABELS "unit;navigation;headless;assets;qualification;provider")
    add_executable(HoroNavigationCrowdDetourTests unit/runtime/navigation/RecastDetourCrowdProviderTests.cpp)
    target_compile_features(HoroNavigationCrowdDetourTests PRIVATE cxx_std_20)
    target_include_directories(HoroNavigationCrowdDetourTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroNavigationCrowdDetourTests PRIVATE HoroEngine::NavigationCrowdDetour)
    horo_register_catch_test(HoroNavigationCrowdDetourTests LABELS "unit;navigation;headless;provider")
else()
    add_executable(HoroNavigationCrowdOmittedTests unit/runtime/navigation/RecastDetourCrowdOmittedTests.cpp)
    target_compile_features(HoroNavigationCrowdOmittedTests PRIVATE cxx_std_20)
    target_include_directories(HoroNavigationCrowdOmittedTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroNavigationCrowdOmittedTests PRIVATE HoroEngine::NavigationCrowdDetour)
    horo_register_catch_test(HoroNavigationCrowdOmittedTests LABELS "unit;navigation;headless;provider")
endif()

add_executable(HoroXRApiTests
        support/AllocationProbe.cpp
        unit/runtime/xr/XRApiContractTests.cpp
        unit/runtime/xr/XRLoaderPreflightTests.cpp
        unit/runtime/xr/XRSpacePoseTests.cpp
        unit/runtime/xr/XRHandTrackingTests.cpp
        unit/runtime/xr/XRLightProjectionTests.cpp
        unit/runtime/xr/XRTrackingSnapshotTests.cpp
        unit/runtime/xr/XRViewRenderPlanTests.cpp
)
target_compile_features(HoroXRApiTests PRIVATE cxx_std_20)
target_include_directories(HoroXRApiTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroXRApiTests PRIVATE HoroEngine::XRApi)
horo_register_catch_test(HoroXRApiTests LABELS "unit;xr;headless")

add_executable(HoroXRRuntimeTests
        support/AllocationProbe.cpp
        unit/runtime/xr/XRProjectSettingsTests.cpp
        unit/runtime/xr/XRFeatureNegotiationTests.cpp
        unit/runtime/xr/XRFakeRuntimeTests.cpp
        unit/runtime/xr/XRFakeRuntimeHostCompositionTests.cpp
        unit/runtime/xr/XRFakeRuntimeSuppliedStepTests.cpp
        unit/runtime/xr/XRFrameLifecycleTests.cpp
        unit/runtime/xr/XRSessionLifecycleTests.cpp
        unit/runtime/xr/XRSpatialAnchorsTests.cpp
        unit/runtime/xr/XRTrackingPublicationTests.cpp
)
target_compile_features(HoroXRRuntimeTests PRIVATE cxx_std_20)
target_include_directories(HoroXRRuntimeTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroXRRuntimeTests PRIVATE HoroEngine::XRRuntime HoroXRRuntimeHostInterface)
horo_register_catch_test(HoroXRRuntimeTests LABELS "unit;xr;headless;lifecycle")

add_executable(HoroXRAnchorPersistenceTests unit/runtime/xr/XRAnchorPersistenceTests.cpp)
target_compile_features(HoroXRAnchorPersistenceTests PRIVATE cxx_std_20)
target_include_directories(HoroXRAnchorPersistenceTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroXRAnchorPersistenceTests PRIVATE HoroEngine::XRAnchorSaveIntegration)
horo_register_catch_test(HoroXRAnchorPersistenceTests LABELS "unit;xr;headless;save;ci-windows")

target_sources(HoroXRApiPublicHeaderConsumer PRIVATE public_headers/XRHandTrackingConsumer.cpp)
add_library(HoroXRFakeRuntimeHostCompositionConsumer OBJECT public_headers/XRFakeRuntimeHostCompositionConsumer.cpp)
target_compile_features(HoroXRFakeRuntimeHostCompositionConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroXRFakeRuntimeHostCompositionConsumer PRIVATE HoroXRRuntimeHostInterface)

add_executable(HoroXRSimulatorTests
        support/AllocationProbe.cpp
        unit/runtime/xr/XRSimulatorScenarioTests.cpp
        unit/runtime/xr/XRSimulatorRuntimeTests.cpp
        unit/runtime/xr/XRSimulatorCaptureTests.cpp
        unit/runtime/xr/XRSimulatorBindingTests.cpp
)
target_compile_features(HoroXRSimulatorTests PRIVATE cxx_std_20)
target_include_directories(HoroXRSimulatorTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroXRSimulatorTests PRIVATE HoroEngine::XRSimulator HoroXRSimulatorHostInterface)
horo_register_catch_test(HoroXRSimulatorTests LABELS "unit;xr;headless;simulator;lifecycle")

target_sources(HoroXRSimulatorPublicHeaderConsumer PRIVATE public_headers/XRSimulatorConsumer.cpp)

add_library(HoroXRSimulatorHostConsumer OBJECT public_headers/XRSimulatorHostConsumer.cpp)
target_compile_features(HoroXRSimulatorHostConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroXRSimulatorHostConsumer PRIVATE HoroXRSimulatorHostInterface)
add_dependencies(HoroXRSimulatorTests HoroXRSimulatorPublicHeaderConsumer HoroXRSimulatorHostConsumer)

add_library(HoroXRSimulatorArtifactsConsumer OBJECT public_headers/SimulatorProjectArtifactsConsumer.cpp)
target_compile_features(HoroXRSimulatorArtifactsConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroXRSimulatorArtifactsConsumer PRIVATE HoroXRSimulatorProjectArtifacts)
add_executable(HoroXRSimulatorArtifactTests unit/application/xr/SimulatorProjectArtifactsTests.cpp)
target_compile_features(HoroXRSimulatorArtifactTests PRIVATE cxx_std_20)
target_include_directories(HoroXRSimulatorArtifactTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroXRSimulatorArtifactTests PRIVATE HoroXRSimulatorProjectArtifacts HoroEngine::PlatformProjectIo)
add_dependencies(HoroXRSimulatorArtifactTests HoroXRSimulatorArtifactsConsumer)
horo_register_catch_test(HoroXRSimulatorArtifactTests LABELS "unit;xr;headless;simulator;project-io")

add_executable(HoroXRSimulatorWorkflowTests
    integration/xr/XRSimulatorWorkflowTests.cpp
    integration/xr/SimulatorPlayHostLifecycleTests.cpp
    support/AllocationProbe.cpp
    support/xr/XRSimulatorSampleProject.cpp)
add_library(HoroXRSimulatorWorkflowConsumer OBJECT public_headers/SimulatorProjectWorkflowConsumer.cpp)
target_compile_features(HoroXRSimulatorWorkflowConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroXRSimulatorWorkflowConsumer PRIVATE HoroXRSimulatorProjectWorkflow)
add_dependencies(HoroXRSimulatorWorkflowTests HoroXRSimulatorWorkflowConsumer)
add_library(HoroEditorDocumentInternalConsumer OBJECT public_headers/EditorDocumentInternalConsumer.cpp)
target_compile_features(HoroEditorDocumentInternalConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroEditorDocumentInternalConsumer PRIVATE HoroEditorDocumentInternal)
add_dependencies(HoroXRSimulatorWorkflowTests HoroEditorDocumentInternalConsumer)
target_include_directories(HoroXRSimulatorWorkflowTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroXRSimulatorWorkflowTests PRIVATE HoroXRSimulatorProjectWorkflow
    HoroEngine::EditorServices HoroEngine::SceneSource HoroEngine::Application
    HoroEngine::Platform HoroEngine::Security HoroXRSimulatorPlayHost HoroEditorXrSceneInternal)
# The materializer is invoked explicitly with a fresh owned output directory;
# ordinary CTest discovery must never run it or require an output environment.
horo_register_catch_test(HoroXRSimulatorWorkflowTests
    LABELS "unit;xr;headless;simulator;workflow"
    TEST_SPEC "~[.materialize]")

target_sources(HoroXRInputBindingsPublicHeaderConsumer PRIVATE public_headers/XRInputBindingsConsumer.cpp)
target_sources(HoroXRCharacterLocomotionPublicHeaderConsumer PRIVATE public_headers/XRCharacterLocomotionConsumer.cpp)
target_sources(HoroXRRuntimePublicHeaderConsumer PRIVATE public_headers/XRProjectSettingsConsumer.cpp)

add_executable(HoroXRCharacterLocomotionTests
    unit/runtime/xr/XRCharacterLocomotionTests.cpp
    unit/runtime/xr/XRLocomotionPolicyTests.cpp
)
target_include_directories(HoroXRCharacterLocomotionTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src/physics)
target_link_libraries(HoroXRCharacterLocomotionTests PRIVATE HoroEngine::XRCharacterLocomotion)
add_dependencies(HoroXRCharacterLocomotionTests HoroXRCharacterLocomotionPublicHeaderConsumer)
horo_register_catch_test(HoroXRCharacterLocomotionTests LABELS "unit;xr;character;headless")

add_executable(HoroXRActionBindingTests unit/runtime/xr/XRActionBindingsTests.cpp unit/runtime/xr/XRInputProjectionTests.cpp)
target_include_directories(HoroXRActionBindingTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroXRActionBindingTests PRIVATE HoroEngine::XRInputBindings)
horo_register_catch_test(HoroXRActionBindingTests LABELS "unit;xr;input;headless;lifecycle")

if(HORO_BUILD_XR_OPENXR)
    add_library(HoroOpenXRApplicationClockConsumer OBJECT public_headers/OpenXRApplicationClockConsumer.cpp)
    target_link_libraries(HoroOpenXRApplicationClockConsumer PRIVATE HoroOpenXRApplicationClock)
    target_compile_features(HoroOpenXRApplicationClockConsumer PRIVATE cxx_std_20)
    add_executable(HoroOpenXRInputClockTests unit/runtime/xr/OpenXRInputClockTests.cpp)
    add_dependencies(HoroOpenXRInputClockTests HoroOpenXRApplicationClockConsumer)
    target_include_directories(HoroOpenXRInputClockTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(HoroOpenXRInputClockTests PRIVATE HoroOpenXRApplicationClock)
    horo_register_catch_test(HoroOpenXRInputClockTests LABELS "unit;xr;headless;host;clock;lifecycle")

    add_executable(HoroOpenXRApplicationBindingsTests unit/runtime/xr/OpenXRApplicationBindingsTests.cpp)
    target_include_directories(HoroOpenXRApplicationBindingsTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(HoroOpenXRApplicationBindingsTests PRIVATE HoroOpenXRApplicationBindings)
    horo_register_catch_test(HoroOpenXRApplicationBindingsTests LABELS "unit;xr;input;headless;host")

    if(TARGET HoroOpenXRApplicationHost)
        add_library(HoroOpenXRApplicationHostConsumer OBJECT public_headers/OpenXRApplicationHostConsumer.cpp)
        target_link_libraries(HoroOpenXRApplicationHostConsumer PRIVATE HoroOpenXRApplicationHost HoroEditorVulkanXrHostInterface)
        target_compile_features(HoroOpenXRApplicationHostConsumer PRIVATE cxx_std_20)
        if(TARGET HoroEditor)
            add_dependencies(HoroEditor HoroOpenXRApplicationHostConsumer)
        endif()
    endif()

    add_executable(HoroOpenXRProductHostTests unit/runtime/xr/OpenXRComponentManifestTests.cpp
        unit/runtime/xr/OpenXRInstalledHostCatalogTests.cpp
        unit/runtime/xr/OpenXRWindowsLoaderImageTests.cpp)
    target_link_libraries(HoroOpenXRProductHostTests PRIVATE HoroOpenXRProductHost HoroHostSignatureDocuments
        nlohmann_json::nlohmann_json MbedTLS::mbedcrypto)
    target_include_directories(HoroOpenXRProductHostTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    if(TARGET HoroEditorOpenXRBootstrap)
        target_sources(HoroOpenXRProductHostTests PRIVATE unit/runtime/xr/EditorOpenXRBootstrapTests.cpp)
        target_link_libraries(HoroOpenXRProductHostTests PRIVATE HoroEditorOpenXRBootstrap)
    endif()
    # Compile every real fixture body on portable XR graphs without constructing a native loader.
    add_library(HoroOpenXRInstalledProductFixtureConsumer OBJECT public_headers/OpenXRInstalledProductFixtureConsumer.cpp)
    target_compile_features(HoroOpenXRInstalledProductFixtureConsumer PRIVATE cxx_std_20)
    target_include_directories(HoroOpenXRInstalledProductFixtureConsumer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/support")
    target_link_libraries(HoroOpenXRInstalledProductFixtureConsumer PRIVATE HoroOpenXRProductHost HoroOpenXRApplicationBindings
        HoroHostSignatureDocuments nlohmann_json::nlohmann_json MbedTLS::mbedcrypto miniz Catch2::Catch2)
    add_dependencies(HoroOpenXRProductHostTests HoroOpenXRInstalledProductFixtureConsumer)
    horo_register_catch_test(HoroOpenXRProductHostTests LABELS "unit;xr;headless;packages;host")

    add_executable(HoroXROpenXRTests unit/runtime/xr/OpenXRFrameTelemetryTests.cpp
        unit/runtime/xr/OpenXRNativeSessionTests.cpp unit/runtime/xr/OpenXRNativePreparationTests.cpp
        unit/runtime/xr/OpenXRSessionRetirementTests.cpp
        unit/runtime/xr/OpenXRSessionEventsTests.cpp
        unit/runtime/xr/OpenXRNativeCensusTests.cpp
        unit/runtime/xr/OpenXRActionBindingsTests.cpp
        unit/runtime/xr/OpenXRActionSamplingTests.cpp
        unit/runtime/xr/OpenXRActionPreparationTests.cpp
        unit/runtime/xr/OpenXRPoseSamplingTests.cpp
        unit/runtime/xr/OpenXRSwapchainTests.cpp unit/runtime/xr/OpenXRFrameCompositorTests.cpp)
    target_include_directories(HoroXROpenXRTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(HoroXROpenXRTests PRIVATE HoroEngine::XROpenXR HoroXROpenXRHostInterface
        HoroXROpenXRAnchorSaveHost HoroOpenXRApplicationClock Vulkan::Headers)
    target_compile_definitions(HoroXROpenXRTests PRIVATE XR_USE_GRAPHICS_API_VULKAN)
    horo_register_catch_test(HoroXROpenXRTests LABELS "unit;xr;headless;native;lifecycle")

    add_library(HoroXROpenXRHostInterfaceConsumer OBJECT public_headers/OpenXRHostInterfaceConsumer.cpp)
    target_link_libraries(HoroXROpenXRHostInterfaceConsumer PRIVATE HoroXROpenXRHostInterface)
endif()

add_executable(HoroTerrainApiTests
        unit/runtime/terrain/FoliageDefinitionTests.cpp
        unit/runtime/terrain/TerrainCompositionTests.cpp
        unit/runtime/terrain/TerrainDescriptorTests.cpp
        unit/runtime/terrain/TerrainFoliageRegistryTests.cpp
        unit/runtime/terrain/TerrainIdentityTests.cpp
)
target_compile_features(HoroTerrainApiTests PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainApiTests PRIVATE HoroEngine::TerrainApi Threads::Threads)
horo_register_catch_test(HoroTerrainApiTests LABELS "unit;terrain;headless")

add_executable(HoroTerrainMaterialTests
        support/AllocationProbe.cpp
        unit/runtime/terrain/TerrainMaterialTests.cpp
        unit/runtime/terrain/TerrainMaterialBindingTests.cpp
)
target_compile_features(HoroTerrainMaterialTests PRIVATE cxx_std_20)
target_include_directories(HoroTerrainMaterialTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroTerrainMaterialTests PRIVATE HoroEngine::TerrainRender Threads::Threads)
horo_register_catch_test(HoroTerrainMaterialTests LABELS "unit;terrain;renderer;headless;lifecycle")
add_executable(HoroTerrainMaterialPublicHeaderConsumer support/TerrainMaterialPublicHeaderConsumer.cpp)
target_compile_features(HoroTerrainMaterialPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainMaterialPublicHeaderConsumer PRIVATE HoroEngine::TerrainRender)
add_test(NAME HoroTerrainMaterialPublicHeaderConsumer COMMAND HoroTerrainMaterialPublicHeaderConsumer)
set_tests_properties(HoroTerrainMaterialPublicHeaderConsumer PROPERTIES LABELS "unit;terrain;renderer;headless")

add_executable(HoroTerrainRenderIntegrationTests
        unit/runtime/terrain/TerrainRenderSnapshotTests.cpp
        unit/runtime/terrain/TerrainTileResourceOwnerTests.cpp)
target_compile_features(HoroTerrainRenderIntegrationTests PRIVATE cxx_std_20)
target_include_directories(HoroTerrainRenderIntegrationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroTerrainRenderIntegrationTests PRIVATE HoroEngine::TerrainRenderIntegration HoroEngine::RenderNull Threads::Threads)
horo_register_catch_test(HoroTerrainRenderIntegrationTests LABELS "unit;terrain;renderer;headless;lifecycle")
target_sources(HoroTerrainRenderIntegrationPublicHeaderConsumer PRIVATE support/TerrainRenderIntegrationPublicHeaderConsumer.cpp)

add_executable(HoroTerrainImportTests
        unit/runtime/terrain/TerrainSourceImportTests.cpp
)
target_compile_features(HoroTerrainImportTests PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainImportTests PRIVATE HoroEngine::TerrainImport)
horo_register_catch_test(HoroTerrainImportTests LABELS "unit;terrain;assets;headless")
add_executable(HoroTerrainPayloadManifestTests unit/runtime/terrain/TerrainPayloadManifestTests.cpp)
target_compile_features(HoroTerrainPayloadManifestTests PRIVATE cxx_std_20)
target_include_directories(HoroTerrainPayloadManifestTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroTerrainPayloadManifestTests PRIVATE HoroEngine::TerrainCook)
horo_register_catch_test(HoroTerrainPayloadManifestTests LABELS "unit;terrain;assets;headless")
add_executable(HoroTerrainPayloadManifestPublicHeaderConsumer support/TerrainPayloadManifestPublicHeaderConsumer.cpp)
target_compile_features(HoroTerrainPayloadManifestPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainPayloadManifestPublicHeaderConsumer PRIVATE HoroEngine::TerrainCook)
add_test(NAME HoroTerrainPayloadManifestPublicHeaderConsumer COMMAND HoroTerrainPayloadManifestPublicHeaderConsumer)
set_tests_properties(HoroTerrainPayloadManifestPublicHeaderConsumer PROPERTIES LABELS "unit;terrain;assets;headless;ci-windows")

add_executable(HoroTerrainSourceArtifactTests
        unit/runtime/terrain/TerrainSourceArtifactTests.cpp
)
target_compile_features(HoroTerrainSourceArtifactTests PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainSourceArtifactTests PRIVATE HoroEngine::TerrainCook)
horo_register_catch_test(HoroTerrainSourceArtifactTests LABELS "unit;terrain;assets;headless")
add_executable(HoroTerrainSourceArtifactPublicHeaderConsumer
        support/TerrainSourceArtifactPublicHeaderConsumer.cpp
)
target_compile_features(HoroTerrainSourceArtifactPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainSourceArtifactPublicHeaderConsumer PRIVATE HoroEngine::TerrainCook)
add_test(NAME HoroTerrainSourceArtifactPublicHeaderConsumer COMMAND HoroTerrainSourceArtifactPublicHeaderConsumer)
set_tests_properties(HoroTerrainSourceArtifactPublicHeaderConsumer PROPERTIES LABELS "unit;terrain;assets;headless;ci-windows")

add_executable(HoroTerrainProducerSnapshotTests
        unit/runtime/terrain/TerrainProducerSnapshotTests.cpp
        unit/runtime/terrain/TerrainProducerSnapshotFoliageTests.cpp
)
target_compile_features(HoroTerrainProducerSnapshotTests PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainProducerSnapshotTests PRIVATE HoroEngine::TerrainProducerIntegration)
horo_register_catch_test(HoroTerrainProducerSnapshotTests LABELS "unit;terrain;foliage;headless;lifecycle;ci-windows")
add_executable(HoroTerrainProducerSnapshotPublicHeaderConsumer support/TerrainProducerSnapshotPublicHeaderConsumer.cpp)
target_compile_features(HoroTerrainProducerSnapshotPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainProducerSnapshotPublicHeaderConsumer PRIVATE HoroEngine::TerrainProducerIntegration)
add_test(NAME HoroTerrainProducerSnapshotPublicHeaderConsumer COMMAND HoroTerrainProducerSnapshotPublicHeaderConsumer)
set_tests_properties(HoroTerrainProducerSnapshotPublicHeaderConsumer PROPERTIES LABELS "unit;terrain;headless;ci-windows")

add_executable(HoroTerrainAuthoringTests unit/editor/TerrainAuthoringDocumentTests.cpp)
target_compile_features(HoroTerrainAuthoringTests PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainAuthoringTests PRIVATE HoroEngine::TerrainAuthoring)
horo_register_catch_test(HoroTerrainAuthoringTests LABELS "unit;editor;terrain;headless;lifecycle")

add_executable(HoroProjectSurfaceSettingsPublicConsumer public_headers/ProjectSurfaceSettingsConsumer.cpp)
target_compile_features(HoroProjectSurfaceSettingsPublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroProjectSurfaceSettingsPublicConsumer PRIVATE HoroEngine::ProjectSurfaceSettings)
add_test(NAME HoroProjectSurfaceSettingsPublicConsumer COMMAND HoroProjectSurfaceSettingsPublicConsumer)
set_tests_properties(HoroProjectSurfaceSettingsPublicConsumer PROPERTIES LABELS "public_headers;project;physics;headless" TIMEOUT 30)

add_executable(HoroProjectSurfaceSettingsTests unit/application/ProjectSurfaceSettingsTests.cpp)
target_compile_features(HoroProjectSurfaceSettingsTests PRIVATE cxx_std_20)
target_link_libraries(HoroProjectSurfaceSettingsTests PRIVATE HoroEngine::ProjectSurfaceSettings)
horo_register_catch_test(HoroProjectSurfaceSettingsTests LABELS "unit;project;physics;headless" PROPERTIES TIMEOUT 90)

add_executable(HoroProjectAssetAuthoredPublicationTests unit/editor/ProjectAssetAuthoredPublicationTests.cpp)
target_compile_features(HoroProjectAssetAuthoredPublicationTests PRIVATE cxx_std_20)
target_include_directories(HoroProjectAssetAuthoredPublicationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroProjectAssetAuthoredPublicationTests PRIVATE HoroEngine::ProjectAssetImportApplication HoroEngine::Platform nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroProjectAssetAuthoredPublicationTests LABELS "unit;assets;terrain;headless")

add_executable(HoroTerrainAuthoringCookHostTests unit/editor/TerrainAuthoringCookHostTests.cpp
        unit/editor/TerrainAuthoringFoliageCookHostTests.cpp)
target_compile_features(HoroTerrainAuthoringCookHostTests PRIVATE cxx_std_20)
target_include_directories(HoroTerrainAuthoringCookHostTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroTerrainAuthoringCookHostTests PRIVATE HoroEngine::TerrainAuthoringApplication
        HoroEngine::ProjectAssetImportApplication HoroEngine::Platform HoroEngine::PlatformImmutableFileStorage)
horo_register_catch_test(HoroTerrainAuthoringCookHostTests LABELS "unit;terrain;assets;headless;lifecycle")

add_executable(HoroTerrainAuthoringApplicationPublicConsumer support/TerrainAuthoringApplicationPublicConsumer.cpp)
target_compile_features(HoroTerrainAuthoringApplicationPublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainAuthoringApplicationPublicConsumer PRIVATE HoroEngine::TerrainAuthoringApplication)

add_executable(HoroTerrainAuthoringSourceCodecTests
        unit/runtime/terrain/TerrainAuthoringSourceCodecTests.cpp)
target_compile_features(HoroTerrainAuthoringSourceCodecTests PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainAuthoringSourceCodecTests PRIVATE HoroEngine::TerrainImport)
horo_register_catch_test(HoroTerrainAuthoringSourceCodecTests LABELS "unit;terrain;headless")

add_executable(HoroTerrainAuthoringSourceCodecPublicConsumer support/TerrainAuthoringSourceCodecPublicConsumer.cpp)
target_compile_features(HoroTerrainAuthoringSourceCodecPublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainAuthoringSourceCodecPublicConsumer PRIVATE HoroEngine::TerrainImport)
add_test(NAME HoroTerrainAuthoringSourceCodecPublicConsumer COMMAND HoroTerrainAuthoringSourceCodecPublicConsumer)
set_tests_properties(HoroTerrainAuthoringSourceCodecPublicConsumer PROPERTIES LABELS "unit;terrain;public_headers;headless")

add_executable(HoroTerrainPaintProducerTests unit/editor/TerrainPaintProducerTests.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/brushes/TerrainPaintProducer.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/TerrainBrushGeometry.cpp)
target_compile_features(HoroTerrainPaintProducerTests PRIVATE cxx_std_20)
target_include_directories(HoroTerrainPaintProducerTests PRIVATE ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace)
target_link_libraries(HoroTerrainPaintProducerTests PRIVATE HoroEngine::TerrainAuthoring)
horo_register_catch_test(HoroTerrainPaintProducerTests LABELS "unit;terrain;editor;headless")

add_executable(HoroFoliageAuthoringTests
        unit/runtime/terrain/FoliageAuthoringSourceTests.cpp
        unit/runtime/terrain/FoliageAuthoredPlacementCookTests.cpp
        unit/editor/FoliageAuthoringToolsTests.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/brushes/FoliagePaintProducer.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/foliage/FoliagePaletteModel.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/foliage/FoliageSelectionModel.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/TerrainBrushGeometry.cpp)
target_compile_features(HoroFoliageAuthoringTests PRIVATE cxx_std_20)
target_include_directories(HoroFoliageAuthoringTests PRIVATE ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace)
target_link_libraries(HoroFoliageAuthoringTests PRIVATE HoroEngine::TerrainAuthoring HoroEngine::TerrainCook)
horo_register_catch_test(HoroFoliageAuthoringTests LABELS "unit;terrain;editor;foliage;headless")

add_executable(HoroLuaDecisionNodeTests unit/runtime/ai/DecisionNodeLuaTests.cpp
    unit/runtime/ai/PerceptionSenseLuaTests.cpp
    support/AllocationProbe.cpp)
target_compile_features(HoroLuaDecisionNodeTests PRIVATE cxx_std_20)
target_include_directories(HoroLuaDecisionNodeTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroLuaDecisionNodeTests PRIVATE HoroEngine::GameplayLua HoroEngine::AI)
horo_register_catch_test(HoroLuaDecisionNodeTests LABELS "unit;ai;headless")

add_executable(HoroDecisionGraphCompilerTests
        unit/runtime/ai/DecisionGraphCompilerTests.cpp
        unit/runtime/ai/DecisionGraphRuntimeTests.cpp
        unit/runtime/ai/DecisionPlanCodecTests.cpp
        unit/runtime/ai/UtilityDecisionTests.cpp
        unit/runtime/ai/DecisionGraphProviderTests.cpp
)
target_compile_features(HoroDecisionGraphCompilerTests PRIVATE cxx_std_20)
target_include_directories(HoroDecisionGraphCompilerTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroDecisionGraphCompilerTests PRIVATE HoroEngine::AI HoroEngine::AISceneIntegration
    HoroEngine::GameplayLua HoroEngine::GameplayModuleHost HoroEngine::GameplayPhysicsIntegration
    HoroEngine::GameplayCharacterIntegration HoroEngine::Platform)
horo_register_catch_test(HoroDecisionGraphCompilerTests LABELS "unit;ai;headless"
    PROPERTIES TIMEOUT 90)

add_executable(HoroDecisionAssetCookHostTests
        unit/application/DecisionAssetCookHostTests.cpp
)
target_compile_features(HoroDecisionAssetCookHostTests PRIVATE cxx_std_20)
target_include_directories(HoroDecisionAssetCookHostTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support
    ${PROJECT_SOURCE_DIR}/src/runtime/assets/cooker/builtin)
target_link_libraries(HoroDecisionAssetCookHostTests PRIVATE HoroEngine::DecisionCookHost
    HoroEngine::Platform HoroEngine::PlatformImmutableFileStorage HoroEngine::ProjectMutationGuard
    HoroEngine::SceneSource HoroEngine::PrefabAuthoring)
horo_register_catch_test(HoroDecisionAssetCookHostTests LABELS "unit;ai;assets;headless;native"
    PROPERTIES TIMEOUT 90)

add_library(HoroLegacyPerceptionGameModule MODULE fixtures/gameplay_module/LegacyPerceptionGameModule.cpp)
target_compile_features(HoroLegacyPerceptionGameModule PRIVATE cxx_std_20)
target_link_libraries(HoroLegacyPerceptionGameModule PRIVATE HoroEngine::GameplayApi)

add_executable(HoroDecisionNodeRegistrationTests unit/runtime/ai/DecisionNodeRegistrationTests.cpp
        unit/runtime/ai/DecisionNodeNativeHostTests.cpp
        unit/runtime/ai/PerceptionSenseNativeHostTests.cpp)
add_dependencies(HoroDecisionNodeRegistrationTests HoroLegacyPerceptionGameModule)
target_compile_definitions(HoroDecisionNodeRegistrationTests PRIVATE
    HORO_TEST_LEGACY_PERCEPTION_MODULE_PATH="$<TARGET_FILE:HoroLegacyPerceptionGameModule>")
target_compile_features(HoroDecisionNodeRegistrationTests PRIVATE cxx_std_20)
target_include_directories(HoroDecisionNodeRegistrationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroDecisionNodeRegistrationTests PRIVATE HoroEngine::AI HoroEngine::GameplayApi HoroEngine::GameplayModuleHost HoroEngine::Platform)
horo_register_catch_test(HoroDecisionNodeRegistrationTests LABELS "unit;ai;headless")

add_executable(HoroTerrainSculptProducerTests unit/editor/TerrainSculptProducerTests.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/brushes/TerrainSculptProducer.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/viewport/TerrainViewportPicking.cpp)
target_compile_features(HoroTerrainSculptProducerTests PRIVATE cxx_std_20)
target_include_directories(HoroTerrainSculptProducerTests PRIVATE ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace)
target_link_libraries(HoroTerrainSculptProducerTests PRIVATE HoroEngine::TerrainAuthoring HoroEngine::Foundation)
horo_register_catch_test(HoroTerrainSculptProducerTests LABELS "unit;editor;terrain;headless")

add_executable(HoroTerrainAssetHostTests unit/editor/TerrainImportPublicationTests.cpp unit/editor/TerrainDocumentHostTests.cpp
        unit/editor/TerrainLayeredDocumentHostTests.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/document/TerrainDocumentHost.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/document/TerrainDocumentResources.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/document/TerrainDocumentPublication.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/document/TerrainDocumentTools.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/brushes/TerrainPaintProducer.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/TerrainBrushGeometry.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/assets/TerrainAssetFormat.cpp
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace/terrain/brushes/TerrainSculptProducer.cpp)
target_compile_features(HoroTerrainAssetHostTests PRIVATE cxx_std_20)
target_include_directories(HoroTerrainAssetHostTests PRIVATE ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace
        ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroTerrainAssetHostTests PRIVATE HoroEngine::TerrainAuthoring HoroEngine::ProjectAssetImportApplication
        HoroEngine::Platform HoroEngine::EditorServices)
horo_register_catch_test(HoroTerrainAssetHostTests LABELS "unit;editor;terrain;headless;lifecycle")

if(HORO_BUILD_EDITOR_GUI)
    add_executable(HoroTerrainWorkspaceTests unit/editor/TerrainWorkspaceTests.cpp)
    target_compile_features(HoroTerrainWorkspaceTests PRIVATE cxx_std_20)
    target_include_directories(HoroTerrainWorkspaceTests PRIVATE ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace
            ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(HoroTerrainWorkspaceTests PRIVATE HoroEngine::Gui HoroEngine::TerrainAuthoring HoroEngine::Platform
        HoroEngine::AISceneIntegration HoroEngine::DecisionCookHost)
    target_compile_definitions(HoroTerrainWorkspaceTests PRIVATE PROJECT_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    horo_register_catch_test(HoroTerrainWorkspaceTests LABELS "unit;editor;terrain;headless;gui")
endif()
target_sources(HoroTerrainAuthoringPublicHeaderConsumer PRIVATE support/TerrainAuthoringPublicHeaderConsumer.cpp)
add_executable(HoroTerrainTileCookTests
        unit/runtime/terrain/TerrainTileCookTests.cpp
)
target_compile_features(HoroTerrainTileCookTests PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainTileCookTests PRIVATE HoroEngine::TerrainCook)
horo_register_catch_test(HoroTerrainTileCookTests LABELS "unit;terrain;assets;headless")
add_executable(HoroTerrainFoliageClusterTests unit/runtime/terrain/FoliageClusterCookTests.cpp)
target_compile_features(HoroTerrainFoliageClusterTests PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainFoliageClusterTests PRIVATE HoroEngine::TerrainCook)
horo_register_catch_test(HoroTerrainFoliageClusterTests LABELS "unit;terrain;foliage;headless")
add_executable(HoroTerrainFoliageClusterPublicHeaderConsumer support/TerrainFoliageClusterPublicHeaderConsumer.cpp)
target_compile_features(HoroTerrainFoliageClusterPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainFoliageClusterPublicHeaderConsumer PRIVATE HoroEngine::TerrainCook)
add_test(NAME HoroTerrainFoliageClusterPublicHeaderConsumer COMMAND HoroTerrainFoliageClusterPublicHeaderConsumer)
set_tests_properties(HoroTerrainFoliageClusterPublicHeaderConsumer PROPERTIES LABELS "unit;terrain;headless")

add_executable(HoroTerrainFoliagePlacementTests
        unit/runtime/terrain/FoliagePlacementCookTests.cpp
)
target_compile_features(HoroTerrainFoliagePlacementTests PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainFoliagePlacementTests PRIVATE HoroEngine::TerrainCook)
horo_register_catch_test(HoroTerrainFoliagePlacementTests LABELS "unit;terrain;foliage;headless")
add_executable(HoroTerrainFoliagePlacementPublicHeaderConsumer support/TerrainFoliagePlacementPublicHeaderConsumer.cpp)
target_compile_features(HoroTerrainFoliagePlacementPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainFoliagePlacementPublicHeaderConsumer PRIVATE HoroEngine::TerrainCook)
add_test(NAME HoroTerrainFoliagePlacementPublicHeaderConsumer COMMAND HoroTerrainFoliagePlacementPublicHeaderConsumer)
set_tests_properties(HoroTerrainFoliagePlacementPublicHeaderConsumer PROPERTIES LABELS "unit;terrain;headless")
add_executable(HoroTerrainAsyncJobsTests
        unit/runtime/terrain/TerrainAsyncJobsTests.cpp
)
target_compile_features(HoroTerrainAsyncJobsTests PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainAsyncJobsTests PRIVATE HoroEngine::TerrainRuntime Threads::Threads)
horo_register_catch_test(HoroTerrainAsyncJobsTests LABELS "unit;terrain;headless")

add_executable(HoroWorldCookIntegrationTests
    unit/world_cook/WorldCookPublicationTests.cpp
    unit/world_cook/MountedWorldLiveCellTests.cpp
    support/AllocationProbe.cpp
)
target_compile_features(HoroWorldCookIntegrationTests PRIVATE cxx_std_20)
target_link_libraries(HoroWorldCookIntegrationTests PRIVATE HoroEngine::WorldCookIntegration HoroEngine::Platform
    HoroEngine::NetworkTransportNull HoroNetworkModeHostInternal HoroNetworkProductHost HoroEditorSceneProductHost
    HoroProjectSceneNavigationHostInternal)
target_compile_definitions(HoroWorldCookIntegrationTests PRIVATE HORO_TEST_NAVIGATION_NATIVE=$<BOOL:${HORO_BUILD_NAVIGATION_RECAST_DETOUR}>)
target_include_directories(HoroWorldCookIntegrationTests PRIVATE
    ${PROJECT_SOURCE_DIR}/tests/support
    ${PROJECT_SOURCE_DIR}/tests/unit/runtime/networking
)
if(HORO_BUILD_NAVIGATION_RECAST_DETOUR)
    target_sources(HoroWorldCookIntegrationTests PRIVATE unit/world_cook/ProjectSceneNavigationRebuildTests.cpp)
    target_include_directories(HoroWorldCookIntegrationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/unit/application)
    target_link_libraries(HoroWorldCookIntegrationTests PRIVATE HoroEngine::PrefabCookHost HoroEngine::ProjectSettings HoroEngine::NavigationRecastDetour
        HoroEngine::PlatformImmutableFileStorage HoroBuiltinAssetCookerHostInternal nlohmann_json::nlohmann_json)
endif()
horo_register_catch_test(HoroWorldCookIntegrationTests LABELS "unit;world_streaming;headless;ci-windows")

add_executable(HoroWorldCookIntegrationConsumer support/WorldCookPublicConsumer.cpp)
target_compile_features(HoroWorldCookIntegrationConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroWorldCookIntegrationConsumer PRIVATE HoroEngine::WorldCookIntegration HoroEngine::Platform)
add_test(NAME HoroWorldCookIntegrationConsumer COMMAND HoroWorldCookIntegrationConsumer)
set_tests_properties(HoroWorldCookIntegrationConsumer PROPERTIES LABELS "unit;world_streaming;headless;ci-windows")

add_executable(HoroWorldArtifactCodecTests
        unit/runtime/world_streaming/WorldArtifactCodecTests.cpp
        unit/runtime/world_streaming/WorldDependencyArtifactTests.cpp)
target_compile_features(HoroWorldArtifactCodecTests PRIVATE cxx_std_20)
target_link_libraries(HoroWorldArtifactCodecTests PRIVATE HoroEngine::WorldStreaming)
horo_register_catch_test(HoroWorldArtifactCodecTests LABELS "unit;world_streaming;headless;ci-windows")

add_executable(HoroWorldArtifactCodecConsumer support/WorldArtifactCodecPublicConsumer.cpp)
target_compile_features(HoroWorldArtifactCodecConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroWorldArtifactCodecConsumer PRIVATE HoroEngine::WorldStreaming)
add_test(NAME HoroWorldArtifactCodecConsumer COMMAND HoroWorldArtifactCodecConsumer)
set_tests_properties(HoroWorldArtifactCodecConsumer PROPERTIES LABELS "unit;world_streaming;headless;ci-windows")

add_executable(HoroWorldStreamingTests
        unit/runtime/world_streaming/CellAttachmentManifestTests.cpp
        unit/runtime/world_streaming/NetworkStreamingAuthorityTests.cpp
        unit/runtime/world_streaming/OriginFrameTests.cpp
        unit/runtime/world_streaming/OriginRebaseTransactionTests.cpp
        unit/runtime/world_streaming/OriginShiftPolicyTests.cpp
        unit/runtime/world_streaming/RuntimeEntityCellExitOperationTests.cpp
        unit/runtime/world_streaming/WorldEntityReferenceFixupTests.cpp
        unit/runtime/world_streaming/CookedWorldIndexManifestTests.cpp
        unit/runtime/world_streaming/FallbackStreamingProviderTests.cpp
        unit/runtime/world_streaming/StreamingBudgetModelTests.cpp
        unit/runtime/world_streaming/StreamingFeatureBudgetReservationsTests.cpp
        unit/runtime/world_streaming/SharedAssetResidencyTests.cpp
        unit/runtime/world_streaming/StreamingCellOperationTests.cpp
        unit/runtime/world_streaming/StreamingCellCandidateTests.cpp
        unit/runtime/world_streaming/StreamingCellArtifactTests.cpp
        unit/runtime/world_streaming/StreamingCellAssetRequestTests.cpp
        unit/runtime/world_streaming/WorldPackageChunkAssignmentTests.cpp
        unit/runtime/world_streaming/StreamingOwnerFrameBudgetTests.cpp
        unit/runtime/world_streaming/StreamingCellActivationTests.cpp
        unit/runtime/world_streaming/StreamingCellDirectionTests.cpp
        unit/runtime/world_streaming/StreamingCellFrameBudgetTests.cpp
        unit/runtime/world_streaming/StreamingCellStateTests.cpp
        unit/runtime/world_streaming/StreamingCellStabilityTests.cpp
        unit/runtime/world_streaming/StreamingFailurePolicyTests.cpp
        unit/runtime/world_streaming/StreamingSchedulerAdmissionTests.cpp
        unit/runtime/world_streaming/WorldDependencyPlanTests.cpp
        unit/runtime/world_streaming/WorldAuthoringContractTests.cpp
        unit/runtime/world_streaming/StreamingDesiredStateTests.cpp
        unit/runtime/world_streaming/StreamingDesiredStateReductionTests.cpp
        unit/runtime/world_streaming/StreamingPriorityPolicyTests.cpp
        unit/runtime/world_streaming/StreamingEvictionPolicyTests.cpp
        unit/runtime/world_streaming/StreamingFairQueueTests.cpp
        unit/runtime/world_streaming/StreamingSourcePlannerTests.cpp
        unit/runtime/world_streaming/StreamingSourcePlannerQualificationTests.cpp
        unit/runtime/world_streaming/StreamingSourcePlannerClockTests.cpp
        unit/runtime/world_streaming/StreamingSourceDescriptorTests.cpp
        unit/runtime/world_streaming/StreamingSourcePrefetchTests.cpp
        unit/runtime/world_streaming/StreamingSourceRangeTests.cpp
        unit/runtime/world_streaming/WorldCellQuantizationTests.cpp
        unit/runtime/world_streaming/WorldPartitionDescriptorTests.cpp
        unit/runtime/world_streaming/WorldLayerFilteringTests.cpp
        unit/runtime/world_streaming/WorldLayerOwnershipModelTests.cpp
        unit/runtime/world_streaming/WorldLayerStateTests.cpp
        unit/runtime/world_streaming/WorldObjectOwnershipTests.cpp
        unit/runtime/world_streaming/WorldPartitionCapabilityProfileTests.cpp
        unit/runtime/world_streaming/WorldPartitionRegistryTests.cpp
        unit/runtime/world_streaming/WorldStreamingFoundationQualificationTests.cpp
        unit/runtime/world_streaming/WorldSpatialAssignmentTests.cpp
        unit/runtime/world_streaming/WorldSpatialObjectDescriptorTests.cpp
        unit/runtime/world_streaming/WorldSpanningObjectPlanTests.cpp
        unit/runtime/world_streaming/WorldStreamingIdentityTests.cpp
        unit/runtime/world_streaming/WorldStreamingRuntimeCompositionTests.cpp
        unit/runtime/world_streaming/WorldStreamingDiagnosticSnapshotTests.cpp
        unit/runtime/world_streaming/WorldStreamingMetricsTests.cpp
        unit/runtime/world_streaming/WorldStreamingTraceTests.cpp
)
target_include_directories(HoroWorldStreamingTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_sources(HoroWorldStreamingPublicHeaderConsumer PRIVATE support/StreamingSourcePlannerPublicContract.cpp)
add_executable(HoroStreamingSourcePlannerBenchmark benchmarks/world_streaming/SourcePlannerBenchmark.cpp)
target_compile_features(HoroStreamingSourcePlannerBenchmark PRIVATE cxx_std_20)
target_compile_definitions(HoroStreamingSourcePlannerBenchmark PRIVATE HORO_BENCHMARK_BUILD_MODE="$<CONFIG>")
target_include_directories(HoroStreamingSourcePlannerBenchmark PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroStreamingSourcePlannerBenchmark PRIVATE HoroEngine::WorldStreaming)
add_test(NAME HoroStreamingSourcePlannerQualification COMMAND HoroStreamingSourcePlannerBenchmark 256)
set_tests_properties(HoroStreamingSourcePlannerQualification PROPERTIES LABELS "unit;world_streaming;headless;qualification;ci-windows" TIMEOUT 90)
add_executable(HoroStreamingSchedulerBenchmark EXCLUDE_FROM_ALL benchmarks/world_streaming/SchedulerBenchmark.cpp)
target_compile_features(HoroStreamingSchedulerBenchmark PRIVATE cxx_std_20)
target_compile_definitions(HoroStreamingSchedulerBenchmark PRIVATE
    HORO_BENCHMARK_BUILD_MODE="$<CONFIG>"
    HORO_BENCHMARK_COMPILER="${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}"
    HORO_BENCHMARK_PLATFORM="${CMAKE_SYSTEM_NAME} ${CMAKE_SYSTEM_PROCESSOR}"
)
target_link_libraries(HoroStreamingSchedulerBenchmark PRIVATE HoroEngine::WorldStreaming)
target_compile_features(HoroWorldStreamingTests PRIVATE cxx_std_20)
target_link_libraries(HoroWorldStreamingTests PRIVATE HoroEngine::WorldStreaming)
horo_register_catch_test(HoroWorldStreamingTests LABELS "unit;world_streaming;headless")

add_executable(HoroPrefabSceneExpansionContractConsumer support/PrefabSceneExpansionPublicHeaderConsumer.cpp)
target_compile_features(HoroPrefabSceneExpansionContractConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabSceneExpansionContractConsumer PRIVATE HoroEngine::PrefabSceneExpansion)
add_test(NAME HoroPrefabSceneExpansionContractConsumer COMMAND HoroPrefabSceneExpansionContractConsumer)
set_tests_properties(HoroPrefabSceneExpansionContractConsumer PROPERTIES LABELS "unit;prefab;headless")

add_executable(HoroPrefabSceneExpansionTests unit/runtime/prefab/PrefabSceneExpansionTests.cpp)
target_compile_features(HoroPrefabSceneExpansionTests PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabSceneExpansionTests PRIVATE HoroEngine::PrefabSceneExpansion)
horo_register_catch_test(HoroPrefabSceneExpansionTests LABELS "unit;prefab;headless")

add_executable(HoroPrefabTemplateCookTests unit/runtime/prefab/PrefabTemplateCookTests.cpp)
target_compile_features(HoroPrefabTemplateCookTests PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabTemplateCookTests PRIVATE HoroEngine::PrefabSceneExpansion)
horo_register_catch_test(HoroPrefabTemplateCookTests LABELS "unit;prefab;headless")

add_executable(HoroPrefabReferenceCorpusTests unit/runtime/prefab/PrefabReferenceCorpusTests.cpp)
target_compile_features(HoroPrefabReferenceCorpusTests PRIVATE cxx_std_20)
target_compile_definitions(HoroPrefabReferenceCorpusTests PRIVATE
    HORO_PREFAB_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/prefab-reference-corpus")
target_link_libraries(HoroPrefabReferenceCorpusTests PRIVATE
    HoroEngine::PrefabSceneExpansion HoroEngine::PrefabRuntime HoroEngine::SceneRuntimeConversion
    nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroPrefabReferenceCorpusTests LABELS "unit;prefab;headless;corpus"
    PROPERTIES TIMEOUT 30 RUN_SERIAL TRUE)

add_executable(HoroPrefabMetricsTests unit/runtime/prefab/PrefabMetricsTests.cpp support/AllocationProbe.cpp)
target_compile_features(HoroPrefabMetricsTests PRIVATE cxx_std_20)
target_include_directories(HoroPrefabMetricsTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_compile_definitions(HoroPrefabMetricsTests PRIVATE
    HORO_PREFAB_CORPUS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/prefab-reference-corpus"
    HORO_PREFAB_QUALIFICATION_BUILD_TYPE="$<CONFIG>"
    HORO_PREFAB_QUALIFICATION_PLATFORM="${CMAKE_SYSTEM_NAME}")
target_link_libraries(HoroPrefabMetricsTests PRIVATE
    HoroEngine::PrefabSceneExpansion HoroEngine::PrefabRuntime HoroEngine::GameplayRuntime)
horo_register_catch_test(HoroPrefabMetricsTests LABELS "unit;prefab;headless;metrics"
    PROPERTIES TIMEOUT 30 RUN_SERIAL TRUE)

add_executable(HoroPrefabParserFuzzTests unit/runtime/prefab/PrefabParserFuzzTests.cpp)
target_compile_features(HoroPrefabParserFuzzTests PRIVATE cxx_std_20)
target_include_directories(HoroPrefabParserFuzzTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_compile_definitions(HoroPrefabParserFuzzTests PRIVATE
    HORO_PREFAB_FUZZ_BASELINES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/prefab-reference-corpus")
target_link_libraries(HoroPrefabParserFuzzTests PRIVATE
    HoroEngine::PrefabAuthoring HoroEngine::PrefabRuntime nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroPrefabParserFuzzTests LABELS "unit;prefab;fuzz;headless"
    PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)

add_executable(HoroPrefabTemplateCookGenerationTests unit/runtime/prefab/PrefabTemplateCookGenerationTests.cpp)
target_compile_features(HoroPrefabTemplateCookGenerationTests PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabTemplateCookGenerationTests PRIVATE HoroEngine::PrefabAuthoring HoroEngine::PrefabRuntime HoroEngine::Platform)
target_include_directories(HoroPrefabTemplateCookGenerationTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
horo_register_catch_test(HoroPrefabTemplateCookGenerationTests LABELS "unit;prefab;headless")

add_executable(HoroPrefabTemplateCookPublicHeaderConsumer support/PrefabTemplateCookPublicHeaderConsumer.cpp)
target_compile_features(HoroPrefabTemplateCookPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabTemplateCookPublicHeaderConsumer PRIVATE HoroEngine::PrefabAuthoring)
add_test(NAME HoroPrefabTemplateCookPublicHeaderConsumer COMMAND HoroPrefabTemplateCookPublicHeaderConsumer)
set_tests_properties(HoroPrefabTemplateCookPublicHeaderConsumer PROPERTIES LABELS "unit;prefab;headless")

add_executable(HoroPhysicsTriggerVolumeHostContractConsumer support/PhysicsTriggerVolumeHostPublicHeaderConsumer.cpp)
target_compile_features(HoroPhysicsTriggerVolumeHostContractConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPhysicsTriggerVolumeHostContractConsumer PRIVATE HoroEngine::PhysicsTriggerVolumeHost)
add_test(NAME HoroPhysicsTriggerVolumeHostContractConsumer COMMAND HoroPhysicsTriggerVolumeHostContractConsumer)
set_tests_properties(HoroPhysicsTriggerVolumeHostContractConsumer PROPERTIES LABELS "unit;physics;host;headless;ci-windows")

add_executable(HoroTriggerVolumeConversionPublicHeaderConsumer support/TriggerVolumeConversionPublicHeaderConsumer.cpp)
target_compile_features(HoroTriggerVolumeConversionPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroTriggerVolumeConversionPublicHeaderConsumer PRIVATE HoroEngine::SceneRuntimeConversion HoroEngine::SceneCook)
add_test(NAME HoroTriggerVolumeConversionPublicHeaderConsumer COMMAND HoroTriggerVolumeConversionPublicHeaderConsumer)
set_tests_properties(HoroTriggerVolumeConversionPublicHeaderConsumer PROPERTIES LABELS "unit;physics;scene;headless;ci-windows")

# Compile-only private boundary contract: this source receives exactly the narrow validation bridge and its model.
add_library(HoroPhysicsReferenceValidationInternalConsumer OBJECT support/PhysicsReferenceValidationInternalContract.cpp)
target_compile_features(HoroPhysicsReferenceValidationInternalConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPhysicsReferenceValidationInternalConsumer PRIVATE
        HoroEngine::PhysicsModel HoroPhysicsReferenceValidationInternal)

add_executable(HoroSceneRuntimeConversionTests unit/scene/SceneRuntimeConversionTests.cpp unit/scene/CookedSceneDefinitionTests.cpp
        unit/scene/ScenePrefabExpansionTests.cpp unit/scene/ScenePrefabExpansionOwnerTests.cpp
        unit/scene/ScenePrefabCanonicalWireTests.cpp unit/scene/ScenePrefabValueOverrideTests.cpp support/AllocationProbe.cpp)
target_sources(HoroSceneRuntimeConversionTests PRIVATE unit/scene/ScenePrefabExpansionQualificationTests.cpp
        unit/scene/ScenePrefabDebugSnapshotTests.cpp
        unit/scene/PrefabBuiltinProjectionTests.cpp
        unit/scene/SceneAnimationPersistenceTests.cpp)
target_include_directories(HoroSceneRuntimeConversionTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_compile_features(HoroSceneRuntimeConversionTests PRIVATE cxx_std_20)
target_link_libraries(HoroSceneRuntimeConversionTests PRIVATE HoroEngine::SceneRuntimeConversion HoroEngine::SceneCook nlohmann_json::nlohmann_json HoroSceneSourceCodecInternal)
horo_register_catch_test(HoroSceneRuntimeConversionTests LABELS "unit;scene;prefab;headless")

add_executable(HoroCharacterSceneProductTests integration/gameplay/CharacterSceneProductTests.cpp
        integration/gameplay/HeadlessCharacterSceneTests.cpp
        integration/gameplay/CharacterSceneProductFixture.h)
target_compile_features(HoroCharacterSceneProductTests PRIVATE cxx_std_20)
target_link_libraries(HoroCharacterSceneProductTests PRIVATE HoroEngine::ProjectSurfaceSettings)
if(HORO_BUILD_NAVIGATION_RECAST_DETOUR AND HORO_BUILD_PHYSICS_NATIVE)
    target_link_libraries(HoroCharacterSceneProductTests PRIVATE HoroEngine::NavigationCrowdDetour HoroEngine::NavigationCrowdDeterministic
        HoroEngine::AnimationAssetCook HoroEngine::AnimationGraphSourceCodec HoroNetworkModeHostInternal HoroEngine::NetworkTransportNull)
    target_include_directories(HoroCharacterSceneProductTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/animation
        ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/networking)
    set_source_files_properties(integration/gameplay/CharacterSceneProductTests.cpp PROPERTIES
        COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/bigobj>")
endif()
target_compile_definitions(HoroCharacterSceneProductTests PRIVATE
        HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>
        HORO_TEST_NAVIGATION_NATIVE=$<BOOL:${HORO_BUILD_NAVIGATION_RECAST_DETOUR}>
        HORO_TEST_CHARACTER_CLI_PATH="$<TARGET_FILE:horo-engine>"
        HORO_TEST_NETWORK_PRODUCT_PACKAGED=$<TARGET_PROPERTY:horo-engine,HORO_NETWORK_PRODUCT_PACKAGED>
        HORO_TEST_SOURCE_ROOT="${PROJECT_SOURCE_DIR}")
target_include_directories(HoroCharacterSceneProductTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/unit/application
        ${CMAKE_CURRENT_SOURCE_DIR}/support
        ${PROJECT_SOURCE_DIR}/src/runtime/assets/cooker/builtin)
target_link_libraries(HoroCharacterSceneProductTests PRIVATE HoroNetworkProductHost HoroEngine::PhysicsTriggerVolumeHost HoroEngine::Platform
        HoroEngine::ProjectSettings HoroEngine::NavigationApi nlohmann_json::nlohmann_json miniz)
add_dependencies(HoroCharacterSceneProductTests horo-engine)
# The generated canonical case runs source/cooked CLI children for both scene sizes.
# Four bounded 90-second children plus fixture setup must fit within the CTest budget.
horo_register_catch_test(HoroCharacterSceneProductTests LABELS "integration;character;scene;editor;headless;product"
        PROPERTIES TIMEOUT 420)

add_executable(HoroHeadlessAnimationProductTests
        support/AllocationProbe.cpp integration/gameplay/HeadlessAnimationProductTests.cpp
        integration/gameplay/HeadlessAnimationProductFixture.h)
target_compile_features(HoroHeadlessAnimationProductTests PRIVATE cxx_std_20)
target_compile_definitions(HoroHeadlessAnimationProductTests PRIVATE
        HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>
        HORO_TEST_SOURCE_ROOT="${PROJECT_SOURCE_DIR}")
target_include_directories(HoroHeadlessAnimationProductTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/support ${CMAKE_CURRENT_SOURCE_DIR}/unit/application
        ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/animation ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/networking
        ${PROJECT_SOURCE_DIR}/src/runtime/assets/cooker/builtin)
target_link_libraries(HoroHeadlessAnimationProductTests PRIVATE
        HoroNetworkProductHost HoroNetworkModeHostInternal HoroEngine::NetworkTransportNull HoroEngine::PhysicsTriggerVolumeHost
        HoroEngine::ProjectSurfaceSettings HoroEngine::PrefabCookHost HoroEngine::AnimationSceneIntegration
        HoroEngine::AnimationAssetSourceCodec HoroEngine::AnimationAssetCook HoroEngine::AnimationGraphSourceCodec
        HoroEngine::Platform HoroEngine::PlatformImmutableFileStorage Threads::Threads nlohmann_json::nlohmann_json miniz)
horo_register_catch_test(HoroHeadlessAnimationProductTests LABELS "integration;animation;scene;headless;product")

add_executable(HoroProjectPhysicsCaptureBoundaryConsumer support/ProjectPhysicsCapturePublicHeaderConsumer.cpp)
target_compile_features(HoroProjectPhysicsCaptureBoundaryConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroProjectPhysicsCaptureBoundaryConsumer PRIVATE HoroEngine::ProjectPhysicsCapture)
add_test(NAME HoroProjectPhysicsCaptureBoundaryConsumer COMMAND HoroProjectPhysicsCaptureBoundaryConsumer)
set_tests_properties(HoroProjectPhysicsCaptureBoundaryConsumer PROPERTIES LABELS "unit;physics;headless;public_headers")

add_executable(HoroPrefabCookPublicHeaderConsumer support/PrefabCookPublicHeaderConsumer.cpp)
add_executable(HoroPrefabSceneCookHostTests
        unit/application/PrefabProjectSettingsCookTests.cpp
        unit/application/PrefabSceneCookHostTests.cpp
        unit/application/CommittedPrefabAssetTests.cpp
        unit/application/AnimationPrefabCookHostTests.cpp
        unit/application/PhysicsTriggerVolumeHostTests.cpp
        unit/application/PrefabTemplateCookHostTests.cpp
        unit/application/PrefabCookSchemaContextTests.cpp
        unit/application/PrefabSceneCookQualificationTests.cpp
        unit/application/PrefabSceneCookHostFixture.h)
target_sources(HoroPrefabSceneCookHostTests PRIVATE unit/application/PrefabMetricCookHostTests.cpp)
target_link_libraries(HoroPrefabSceneCookHostTests PRIVATE HoroEngine::PrefabProjectSettings HoroEngine::ReleaseProcess)
target_link_libraries(HoroPrefabSceneCookHostTests PRIVATE HoroNetworkProductHost HoroEngine::DecisionCookHost)
target_compile_features(HoroPrefabSceneCookHostTests PRIVATE cxx_std_20)
target_include_directories(HoroPrefabSceneCookHostTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/animation)
target_link_libraries(HoroPrefabSceneCookHostTests PRIVATE
        HoroEngine::AnimationAssetCook HoroEngine::AnimationSceneIntegration HoroEngine::AnimationGraphSourceCodec
        HoroEngine::Runtime HoroEngine::Platform Threads::Threads)
# Shared AssetCook test fixtures compile their builtin registration helper even
# when the host test selects SettingsCooker. Keep that test-only boundary narrow.
target_include_directories(HoroPrefabSceneCookHostTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/support
        ${PROJECT_SOURCE_DIR}/src/runtime/assets/cooker/builtin)
target_link_libraries(HoroPrefabSceneCookHostTests PRIVATE HoroScenePhysicsHost HoroEngine::PhysicsTriggerVolumeHost HoroEngine::PrefabCookHost HoroEngine::PrefabRuntime HoroEngine::SceneSource nlohmann_json::nlohmann_json miniz)
horo_register_catch_test(HoroPrefabSceneCookHostTests LABELS "unit;prefab;headless;host")
target_compile_features(HoroPrefabCookPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabCookPublicHeaderConsumer PRIVATE HoroEngine::SceneRuntimeConversion HoroEngine::SceneCook HoroEngine::Assets HoroEngine::PrefabCookHost)
add_test(NAME HoroPrefabCookPublicHeaderConsumer COMMAND HoroPrefabCookPublicHeaderConsumer)
set_tests_properties(HoroPrefabCookPublicHeaderConsumer PROPERTIES LABELS "unit;prefab;headless;public_headers")

add_executable(HoroCookedPrefabTests unit/runtime/prefab/CookedPrefabTests.cpp)
target_compile_features(HoroCookedPrefabTests PRIVATE cxx_std_20)
target_link_libraries(HoroCookedPrefabTests PRIVATE HoroEngine::Prefab)
horo_register_catch_test(HoroCookedPrefabTests LABELS "unit;prefab;headless")

add_executable(HoroPrefabTemplateProviderTests
    unit/runtime/prefab/PrefabTemplateProviderTests.cpp
    unit/runtime/prefab/PrefabTemplateProjectionTests.cpp)
target_compile_features(HoroPrefabTemplateProviderTests PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabTemplateProviderTests PRIVATE HoroEngine::PrefabRuntime HoroEngine::PrefabAuthoring)
horo_register_catch_test(HoroPrefabTemplateProviderTests LABELS "unit;prefab;headless")

add_executable(HoroPrefabSpawnServiceTests unit/runtime/prefab/PrefabSpawnServiceTests.cpp
    unit/runtime/prefab/PrefabSpawnProjectPolicyTests.cpp
    unit/runtime/prefab/PrefabSpawnLifecycleTests.cpp)
target_compile_features(HoroPrefabSpawnServiceTests PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabSpawnServiceTests PRIVATE HoroEngine::PrefabRuntime HoroEngine::GameplayRuntime)
horo_register_catch_test(HoroPrefabSpawnServiceTests LABELS "unit;prefab;gameplay;headless")

add_executable(HoroPrefabSpawnPublicHeaderConsumer support/PrefabSpawnPublicHeaderConsumer.cpp)
target_compile_features(HoroPrefabSpawnPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabSpawnPublicHeaderConsumer PRIVATE HoroEngine::PrefabRuntime HoroEngine::GameplayRuntime)
add_test(NAME HoroPrefabSpawnPublicHeaderConsumer COMMAND HoroPrefabSpawnPublicHeaderConsumer)
set_tests_properties(HoroPrefabSpawnPublicHeaderConsumer PROPERTIES LABELS "unit;prefab;gameplay;headless")

add_executable(HoroPrefabBuiltinProjectionPublicConsumer support/PrefabBuiltinProjectionPublicConsumer.cpp)
target_compile_features(HoroPrefabBuiltinProjectionPublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabBuiltinProjectionPublicConsumer PRIVATE HoroEngine::PrefabRuntime HoroEngine::SceneRuntimeConversion)
add_test(NAME HoroPrefabBuiltinProjectionPublicConsumer COMMAND HoroPrefabBuiltinProjectionPublicConsumer)
set_tests_properties(HoroPrefabBuiltinProjectionPublicConsumer PROPERTIES LABELS "unit;prefab;headless;public_headers;ci-windows")

add_executable(HoroPrefabTemplateProviderPublicHeaderConsumer support/PrefabTemplateProviderPublicHeaderConsumer.cpp)
target_compile_features(HoroPrefabTemplateProviderPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabTemplateProviderPublicHeaderConsumer PRIVATE HoroEngine::PrefabRuntime)
add_test(NAME HoroPrefabTemplateProviderPublicHeaderConsumer COMMAND HoroPrefabTemplateProviderPublicHeaderConsumer)
set_tests_properties(HoroPrefabTemplateProviderPublicHeaderConsumer PROPERTIES LABELS "unit;prefab;headless")

add_executable(HoroPrefabTests
        unit/runtime/prefab/PrefabComponentResolutionTests.cpp
        unit/runtime/prefab/PrefabComponentCodecTests.cpp
        unit/runtime/prefab/PrefabComponentSchemaTests.cpp
        unit/runtime/prefab/PrefabDependencyGraphTests.cpp
        unit/runtime/prefab/PrefabDiagnosticsTests.cpp
        unit/runtime/prefab/PrefabDebugSnapshotTests.cpp
        unit/runtime/prefab/PrefabDocumentTests.cpp
        unit/runtime/prefab/PrefabDocumentSerializationTests.cpp
        unit/runtime/prefab/PrefabIdentityTests.cpp
        unit/runtime/prefab/PrefabLimitsTests.cpp
        unit/runtime/prefab/PrefabSceneIdentityRemapTests.cpp
        unit/runtime/prefab/PrefabSourceResolverTests.cpp
        unit/runtime/prefab/PrefabValueOverrideTests.cpp
)
target_compile_features(HoroPrefabTests PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabTests PRIVATE HoroEngine::PrefabAuthoring)
horo_register_catch_test(HoroPrefabTests LABELS "unit;prefab;headless")

foreach(horo_physics_probe IN ITEMS iOS Linux Darwin)
    set(horo_physics_expected "Canonical Physics is not qualified for this target")
    if(horo_physics_probe STREQUAL "Linux")
        set(horo_physics_expected "Canonical Physics supports Linux/Windows x86_64 only")
    elseif(horo_physics_probe STREQUAL "Darwin")
        set(horo_physics_expected "Canonical Physics requires macOS 14 or newer")
    endif()
    add_test(NAME HoroPhysicsRejectsUnsupported${horo_physics_probe} COMMAND ${CMAKE_COMMAND}
        -DHORO_SOURCE_DIR=${PROJECT_SOURCE_DIR}
        -DHORO_SYSTEM=${horo_physics_probe} -DHORO_PROCESSOR=arm64 -DHORO_DEPLOYMENT=13
        "-DHORO_EXPECTED_ERROR=${horo_physics_expected}"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/VerifyPhysicsUnsupportedTarget.cmake)
endforeach()
if(HORO_BUILD_PHYSICS_NATIVE)
    add_executable(HoroPhysicsNativeBoundaryTests
        unit/runtime/physics/CanonicalNativeBoundaryTests.cpp
        unit/runtime/physics/CanonicalContainmentTests.cpp
        unit/runtime/physics/CanonicalPhysicsRuntimeTests.cpp
        unit/runtime/physics/CanonicalWorldSettingsTests.cpp)
    target_compile_features(HoroPhysicsNativeBoundaryTests PRIVATE cxx_std_20)
    target_include_directories(HoroPhysicsNativeBoundaryTests PRIVATE ${PROJECT_SOURCE_DIR}/src/physics)
    target_link_libraries(HoroPhysicsNativeBoundaryTests PRIVATE HoroEngine::Physics Jolt)
    horo_register_catch_test(HoroPhysicsNativeBoundaryTests LABELS "unit;physics;headless")
    add_test(NAME HoroPhysicsNotices COMMAND ${CMAKE_COMMAND}
        -DHORO_BINARY_DIR=${CMAKE_BINARY_DIR}
        -DHORO_DATA_DIR=${CMAKE_INSTALL_DATADIR}
        -DHORO_CONFIG=$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/VerifyPhysicsNotices.cmake)
endif()
add_executable(HoroGameplayRuntimeTests
        support/AllocationProbe.cpp
        unit/gameplay/BehaviorRuntimeRestoreTests.cpp
        unit/gameplay/BehaviorRuntimeTests.cpp
        unit/gameplay/ComponentRegistryTests.cpp
        unit/gameplay/GameAssetTypeRegistryTests.cpp
        unit/gameplay/GameplayRegistrationTests.cpp
        unit/gameplay/ReplicationRegistrationTests.cpp
)
target_compile_features(HoroGameplayRuntimeTests PRIVATE cxx_std_20)
target_include_directories(HoroGameplayRuntimeTests PRIVATE "${PROJECT_SOURCE_DIR}/tests/helpers")
target_include_directories(HoroGameplayRuntimeTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(HoroGameplayRuntimeTests PRIVATE HoroEngine::GameplayRuntime)
target_link_libraries(HoroGameplayRuntimeTests PRIVATE HoroEngine::GameplayModuleHost HoroEngine::Platform)
horo_add_gameplay_module(HoroTestGameModule
        MODULE_ID game.tests
        INPUT_MANIFEST_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/HoroTestGameModule/input-manifest.txt"
        NO_MANIFEST
        SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/gameplay_module/TestGameModule.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/gameplay_module/BehaviorRestoreFixture.h
                ${CMAKE_CURRENT_SOURCE_DIR}/helpers/GameplayRetirementFixture.h
                ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/gameplay_module/CharacterClientBehavior.cpp
)
target_include_directories(HoroTestGameModule PRIVATE "${PROJECT_SOURCE_DIR}/tests/helpers")
target_compile_definitions(HoroTestGameModule PRIVATE HORO_TEST_GAMEPLAY_PHYSICS=1 HORO_TEST_GAMEPLAY_NAVIGATION=1 HORO_TEST_GAMEPLAY_UI=1)
target_link_libraries(HoroTestGameModule PRIVATE HoroEngine::GameplayPhysicsIntegration HoroEngine::GameplayCharacterIntegration HoroEngine::PrefabRuntime HoroEngine::GameplayNavigationIntegration HoroEngine::RuntimeUi)
get_property(HORO_TEST_GAME_MODULE_REVISION_FILE TARGET HoroTestGameModule PROPERTY HORO_GAMEPLAY_DESCRIPTOR_REVISION_FILE)
target_compile_definitions(HoroWorldCookIntegrationTests PRIVATE
    HORO_TEST_GAME_MODULE_PATH="$<TARGET_FILE:HoroTestGameModule>"
    HORO_TEST_GAME_MODULE_REVISION_PATH="${HORO_TEST_GAME_MODULE_REVISION_FILE}")
add_dependencies(HoroWorldCookIntegrationTests HoroTestGameModule)
if(TARGET HoroGnsSecureProductChild)
    horo_add_gameplay_module(HoroActionTagTestModule
        MODULE_ID game.action_tag_test
        INPUT_MANIFEST_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/HoroActionTagTestModule/input-manifest.txt"
        NO_MANIFEST
        SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/gameplay_module/ActionTagTestModule.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/gameplay_module/ActionTagTestSchema.h)
    get_property(HORO_ACTION_TAG_TEST_MODULE_REVISION_FILE TARGET HoroActionTagTestModule PROPERTY HORO_GAMEPLAY_DESCRIPTOR_REVISION_FILE)
    target_compile_definitions(HoroGnsSecureProductChild PRIVATE
        HORO_TEST_GAME_MODULE_PATH="$<TARGET_FILE:HoroTestGameModule>"
        HORO_TEST_GAME_MODULE_REVISION_PATH="${HORO_TEST_GAME_MODULE_REVISION_FILE}"
        HORO_ACTION_TAG_TEST_MODULE_PATH="$<TARGET_FILE:HoroActionTagTestModule>"
        HORO_ACTION_TAG_TEST_MODULE_REVISION_PATH="${HORO_ACTION_TAG_TEST_MODULE_REVISION_FILE}")
    add_dependencies(HoroGnsSecureProductChild HoroTestGameModule HoroActionTagTestModule)
endif()
target_compile_definitions(HoroNetworkModeHostIntegrationTests PRIVATE
    HORO_TEST_GAME_MODULE_PATH="$<TARGET_FILE:HoroTestGameModule>"
    HORO_TEST_GAME_MODULE_REVISION_PATH="${HORO_TEST_GAME_MODULE_REVISION_FILE}")
add_dependencies(HoroNetworkModeHostIntegrationTests HoroTestGameModule)
target_compile_definitions(HoroCharacterSceneProductTests PRIVATE
    HORO_TEST_GAME_MODULE_PATH="$<TARGET_FILE:HoroTestGameModule>"
    HORO_TEST_GAME_MODULE_REVISION_PATH="${HORO_TEST_GAME_MODULE_REVISION_FILE}")
add_dependencies(HoroCharacterSceneProductTests HoroTestGameModule)
target_compile_definitions(HoroGameplayRuntimeTests PRIVATE
    HORO_TEST_GAME_MODULE_PATH="$<TARGET_FILE:HoroTestGameModule>"
    HORO_TEST_GAME_MODULE_REVISION_PATH="${HORO_TEST_GAME_MODULE_REVISION_FILE}")
add_dependencies(HoroGameplayRuntimeTests HoroTestGameModule)
target_include_directories(HoroCinematicRuntimeTests PRIVATE "${PROJECT_SOURCE_DIR}/tests/helpers")
target_compile_definitions(HoroCinematicRuntimeTests PRIVATE
        HORO_TEST_GAME_MODULE_PATH="$<TARGET_FILE:HoroTestGameModule>"
        HORO_TEST_GAME_MODULE_REVISION_PATH="${HORO_TEST_GAME_MODULE_REVISION_FILE}"
)
add_dependencies(HoroCinematicRuntimeTests HoroTestGameModule)
add_executable(HoroGameplayNavigationTests
        unit/gameplay/GameplayFormationTests.cpp
        unit/gameplay/GameplayNavigationContextTests.cpp
        unit/gameplay/GameplayNavigationHostTests.cpp
        ${PROJECT_SOURCE_DIR}/examples/gameplay-ai/source/gameplay/GuardTargetBeacon.cpp)
target_compile_features(HoroGameplayNavigationTests PRIVATE cxx_std_20)
target_include_directories(HoroGameplayNavigationTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support" "${CMAKE_CURRENT_SOURCE_DIR}/helpers")
target_link_libraries(HoroGameplayNavigationTests PRIVATE HoroEngine::GameplayNavigationIntegration HoroEngine::GameplayLua HoroEngine::GameplayModuleHost HoroEngine::Platform)
target_compile_definitions(HoroGameplayNavigationTests PRIVATE
    HORO_TEST_GAME_MODULE_PATH="$<TARGET_FILE:HoroTestGameModule>"
    HORO_TEST_GAME_MODULE_REVISION_PATH="${HORO_TEST_GAME_MODULE_REVISION_FILE}")
add_dependencies(HoroGameplayNavigationTests HoroTestGameModule)
if(HORO_BUILD_NAVIGATION_RECAST_DETOUR)
    target_link_libraries(HoroGameplayNavigationTests PRIVATE HoroEngine::NavigationRecastDetour)
    target_compile_definitions(HoroGameplayNavigationTests PRIVATE HORO_TEST_NAVIGATION_DETOUR=1)
endif()
horo_register_catch_test(HoroGameplayNavigationTests LABELS "unit;gameplay;navigation;headless;lifecycle;ci-navigation")
add_executable(HoroGameplayNavigationPublicConsumer support/GameplayNavigationPublicConsumer.cpp)
target_link_libraries(HoroGameplayNavigationPublicConsumer PRIVATE HoroEngine::GameplayNavigationIntegration)
add_test(NAME HoroGameplayNavigationPublicConsumer COMMAND HoroGameplayNavigationPublicConsumer)
set_tests_properties(HoroGameplayNavigationPublicConsumer PROPERTIES LABELS "unit;gameplay;navigation;headless;public_headers;ci-windows;ci-navigation")

add_executable(HoroGameModuleHostPublicHeaderConsumer support/GameModuleHostPublicHeaderConsumer.cpp)
target_compile_features(HoroGameModuleHostPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroGameModuleHostPublicHeaderConsumer PRIVATE HoroEngine::GameplayModuleHost)
add_test(NAME HoroGameModuleHostPublicHeaderConsumer COMMAND HoroGameModuleHostPublicHeaderConsumer)
set_tests_properties(HoroGameModuleHostPublicHeaderConsumer PROPERTIES LABELS "unit;gameplay;headless;public_headers")

add_executable(HoroGameModuleHostTests
        unit/gameplay/GameModuleHostTests.cpp
        unit/gameplay/GameModuleContentPersistenceTests.cpp
        unit/gameplay/GameModuleRetirementTests.cpp
        support/AllocationProbe.cpp
)
target_include_directories(HoroGameModuleHostTests PRIVATE "${PROJECT_SOURCE_DIR}/tests/helpers" "${PROJECT_SOURCE_DIR}/tests/support")
target_compile_features(HoroGameModuleHostTests PRIVATE cxx_std_20)
target_compile_definitions(HoroGameModuleHostTests PRIVATE
        HORO_TEST_GAME_MODULE_PATH="$<TARGET_FILE:HoroTestGameModule>"
        HORO_TEST_GAME_MODULE_REVISION_PATH="${HORO_TEST_GAME_MODULE_REVISION_FILE}"
)
target_link_libraries(HoroGameModuleHostTests PRIVATE HoroEngine::GameplayModuleHost HoroEngine::GameplayPhysicsIntegration
    HoroEngine::GameplayCharacterIntegration HoroEngine::GameplayAnimationScene HoroEngine::Platform)
add_dependencies(HoroGameModuleHostTests HoroTestGameModule)
horo_add_gameplay_module(HoroTestAiGameModule
    MODULE_ID game.ai.tests
    INPUT_MANIFEST_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/HoroTestAiGameModule/input-manifest.txt"
    NO_MANIFEST
    SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/gameplay_module/AiGameModule.cpp)
target_link_libraries(HoroTestAiGameModule PRIVATE HoroEngine::GameplayAiIntegration)
get_property(HORO_TEST_AI_MODULE_REVISION_FILE TARGET HoroTestAiGameModule PROPERTY HORO_GAMEPLAY_DESCRIPTOR_REVISION_FILE)
target_compile_definitions(HoroWorldCookIntegrationTests PRIVATE
    HORO_TEST_AI_MODULE_PATH="$<TARGET_FILE:HoroTestAiGameModule>"
    HORO_TEST_AI_MODULE_REVISION_PATH="${HORO_TEST_AI_MODULE_REVISION_FILE}")
add_dependencies(HoroWorldCookIntegrationTests HoroTestAiGameModule)
if(HORO_BUILD_NAVIGATION_RECAST_DETOUR AND HORO_BUILD_PHYSICS_NATIVE)
    add_dependencies(HoroCharacterSceneProductTests HoroTestAiGameModule)
    target_compile_definitions(HoroCharacterSceneProductTests PRIVATE
        HORO_TEST_AI_MODULE_PATH="$<TARGET_FILE:HoroTestAiGameModule>"
        HORO_TEST_AI_MODULE_REVISION_PATH="${HORO_TEST_AI_MODULE_REVISION_FILE}")
endif()
add_dependencies(HoroDecisionGraphCompilerTests HoroTestAiGameModule)
target_compile_definitions(HoroDecisionGraphCompilerTests PRIVATE
    HORO_TEST_AI_MODULE_PATH="$<TARGET_FILE:HoroTestAiGameModule>"
    HORO_TEST_AI_MODULE_REVISION_PATH="${HORO_TEST_AI_MODULE_REVISION_FILE}")
add_dependencies(HoroDecisionNodeRegistrationTests HoroTestAiGameModule)
target_compile_definitions(HoroDecisionNodeRegistrationTests PRIVATE
    HORO_TEST_AI_MODULE_PATH="$<TARGET_FILE:HoroTestAiGameModule>"
    HORO_TEST_AI_MODULE_REVISION_PATH="${HORO_TEST_AI_MODULE_REVISION_FILE}")
add_executable(HoroGameplayAiTests
    support/AllocationProbe.cpp
    unit/gameplay/GameplayAiCapabilityTests.cpp
    unit/gameplay/GameplayAiScriptTests.cpp
    unit/gameplay/GameplayAiHostTests.cpp)
target_compile_features(HoroGameplayAiTests PRIVATE cxx_std_20)
target_include_directories(HoroGameplayAiTests PRIVATE "${PROJECT_SOURCE_DIR}/tests/helpers")
target_link_libraries(HoroGameplayAiTests PRIVATE HoroEngine::GameplayAiScriptBridge HoroEngine::GameplayModuleHost)
target_compile_definitions(HoroGameplayAiTests PRIVATE
    HORO_TEST_AI_MODULE_PATH="$<TARGET_FILE:HoroTestAiGameModule>"
    HORO_TEST_AI_MODULE_REVISION_PATH="${HORO_TEST_AI_MODULE_REVISION_FILE}")
add_dependencies(HoroGameplayAiTests HoroTestAiGameModule)
horo_register_catch_test(HoroGameplayAiTests LABELS "unit;gameplay;ai;headless")
if(NOT CMAKE_CROSSCOMPILING)
    add_test(NAME HoroGameplayAiGuardSdkQualification COMMAND "${CMAKE_COMMAND}"
        "-DSDK_DIR=${HORO_GAMEPLAY_SDK_PACKAGE_DIR}"
        "-DEXAMPLE_DIR=${PROJECT_SOURCE_DIR}/examples/gameplay-ai"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/gameplay-ai-guard-sdk"
        "-DCTEST_COMMAND=${CMAKE_CTEST_COMMAND}"
        "-DGENERATOR=${CMAKE_GENERATOR}" "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
        "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}" "-DBUILD_CONFIG=$<CONFIG>"
        "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}" "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}" "-DCMAKE_LINKER=${CMAKE_LINKER}"
        "-DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}" "-DCMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}"
        "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/GameplayAiGuardSdkQualification.cmake")
    set_tests_properties(HoroGameplayAiGuardSdkQualification PROPERTIES LABELS "integration;gameplay;ai;sdk;headless;ci-windows"
        RUN_SERIAL TRUE TIMEOUT 180)
endif()
add_executable(HoroGameplayAiContractConsumer support/GameplayAiContractConsumer.cpp)
target_compile_features(HoroGameplayAiContractConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroGameplayAiContractConsumer PRIVATE HoroEngine::GameplayAiScriptBridge HoroEngine::GameplayModuleHost)
add_test(NAME HoroGameplayAiContractConsumer COMMAND HoroGameplayAiContractConsumer)
set_tests_properties(HoroGameplayAiContractConsumer PROPERTIES LABELS "public_headers;ci-windows;sonar-coverage")

add_executable(HoroGameplayPhysicsTests unit/gameplay/GameplayPhysicsContextTests.cpp
    integration/gameplay/GameplayCharacterContextTests.cpp
    integration/gameplay/LuaCharacterLifecycleTests.cpp
    integration/gameplay/GameplayPhysicsHostTests.cpp
    integration/gameplay/GameplayServiceSceneTests.cpp
    integration/gameplay/HeadlessSceneLoadBoundaryTests.cpp
    integration/gameplay/GameplayRetirementHostTests.cpp
    integration/gameplay/PrefabGameplayHostTests.cpp
    integration/gameplay/PrefabAtomicOwnerTests.cpp
    integration/gameplay/HeadlessDecisionReplayProductProof.cpp
    integration/gameplay/HeadlessGameplayHearingTests.cpp
    integration/gameplay/PrefabNetworkPublicationTests.cpp
    integration/gameplay/GameplayCharacterSlopeTests.cpp
    integration/gameplay/GameplayCharacterAirborneTests.cpp
    integration/gameplay/GameplayCharacterGeometryTests.cpp
    integration/gameplay/GameplayCharacterStepTests.cpp
    integration/gameplay/LuaPhysicsLifecycleTests.cpp)
# This cooked Scene integration fixture exceeds the standard MSVC COFF section limit.
set_property(SOURCE integration/gameplay/PrefabAtomicOwnerTests.cpp APPEND PROPERTY
    COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/bigobj>")
target_compile_features(HoroGameplayPhysicsTests PRIVATE cxx_std_20)
target_include_directories(HoroGameplayPhysicsTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support" "${PROJECT_SOURCE_DIR}/tests/helpers" "${PROJECT_SOURCE_DIR}/tests/unit/runtime/physics"
    "${PROJECT_SOURCE_DIR}/tests/unit/runtime/ai")
target_compile_definitions(HoroGameplayPhysicsTests PRIVATE
    HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>
    HORO_TEST_SOURCE_ROOT="${PROJECT_SOURCE_DIR}"
    HORO_TEST_GAME_MODULE_PATH="$<TARGET_FILE:HoroTestGameModule>"
    HORO_TEST_GAME_MODULE_REVISION_PATH="${HORO_TEST_GAME_MODULE_REVISION_FILE}"
    HORO_TEST_AI_MODULE_PATH="$<TARGET_FILE:HoroTestAiGameModule>"
    HORO_TEST_AI_MODULE_REVISION_PATH="${HORO_TEST_AI_MODULE_REVISION_FILE}")
target_compile_definitions(HoroGameplayPhysicsTests PRIVATE HORO_TEST_HEADLESS_ENGINE_PATH="$<TARGET_FILE:horo-engine>")
target_link_libraries(HoroGameplayPhysicsTests PRIVATE HoroEngine::GameplayPhysicsIntegration HoroEngine::GameplayCharacterIntegration HoroEngine::GameplayModuleHost HoroEngine::Platform
    HoroNetworkProductHost HoroEngine::ProjectSettings nlohmann_json::nlohmann_json)
add_dependencies(HoroGameplayPhysicsTests HoroTestGameModule HoroTestAiGameModule horo-engine)
horo_register_catch_test(HoroGameplayPhysicsTests LABELS "unit;gameplay;physics;headless")
add_test(NAME HoroGameplayProductLaunchContract
    COMMAND "${CMAKE_COMMAND}" "-DENGINE=$<TARGET_FILE:horo-engine>" "-DMODULE=$<TARGET_FILE:HoroTestGameModule>"
    "-DREVISION_FILE=${HORO_TEST_GAME_MODULE_REVISION_FILE}" "-DSOURCE_ROOT=${PROJECT_SOURCE_DIR}"
    "-DPHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>"
    "-DPROCESS_TIMEOUT=$<IF:$<BOOL:${HORO_CI_SONAR_COVERAGE}>,120,30>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/GameplayProductLaunchContract.cmake")
# Twenty-five sequential native CLI launches each retain their own 30-second bound (120 under coverage).
# The aggregate contract also needs that startup/retirement budget on loaded non-instrumented hosts.
set_tests_properties(HoroGameplayProductLaunchContract PROPERTIES LABELS "integration;gameplay;physics;headless;product" TIMEOUT 900)
add_executable(HoroGameplayPhysicsPublicHeaderConsumer support/GameplayPhysicsPublicHeaderConsumer.cpp)
target_compile_features(HoroGameplayPhysicsPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroGameplayPhysicsPublicHeaderConsumer PRIVATE HoroEngine::GameplayPhysicsIntegration HoroEngine::GameplayCharacterIntegration)
add_test(NAME HoroGameplayPhysicsPublicHeaderConsumer COMMAND HoroGameplayPhysicsPublicHeaderConsumer)
add_executable(HoroGameplayPhysicsSdkHostConsumer support/GameplayPhysicsSdkHostConsumer.cpp)
target_compile_features(HoroGameplayPhysicsSdkHostConsumer PRIVATE cxx_std_20)
target_compile_definitions(HoroGameplayPhysicsSdkHostConsumer PRIVATE HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>)
target_link_libraries(HoroGameplayPhysicsSdkHostConsumer PRIVATE HoroEngine::GameplayPhysicsIntegration HoroEngine::GameplayCharacterIntegration HoroEngine::GameplayModuleHost HoroEngine::Platform)
add_test(NAME HoroGameplayPhysicsSdkContract COMMAND ${CMAKE_COMMAND}
    "-DSDK_DIR=${HORO_GAMEPLAY_SDK_PACKAGE_DIR}"
    "-DFIXTURE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/gameplay_physics_sdk"
    "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/physics_sdk_contract"
    "-DHOST_CONSUMER=$<TARGET_FILE:HoroGameplayPhysicsSdkHostConsumer>"
    "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
    "-DCMAKE_LINKER=${CMAKE_LINKER}"
    "-DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}"
    "-DCMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}"
    "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
    "-DGENERATOR=${CMAKE_GENERATOR}"
    "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
    "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
    "-DBUILD_CONFIG=$<CONFIG>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/GameplayPhysicsSdkContract.cmake")
set_tests_properties(HoroGameplayPhysicsSdkContract PROPERTIES LABELS "gameplay;physics;sdk;headless" RUN_SERIAL TRUE TIMEOUT 120)
add_executable(HoroGameplayRuntimeUiSdkHostConsumer
        support/GameplayRuntimeUiSdkHostConsumer.cpp
        unit/runtime/ui/UiHotReloadTestFixture.cpp
        unit/runtime/renderer/RenderFrontendTestSupport.cpp
        support/AllocationProbe.cpp)
target_compile_features(HoroGameplayRuntimeUiSdkHostConsumer PRIVATE cxx_std_20)
target_include_directories(HoroGameplayRuntimeUiSdkHostConsumer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/helpers" "${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/ui")
target_link_libraries(HoroGameplayRuntimeUiSdkHostConsumer PRIVATE HoroEngine::RuntimeUi HoroEngine::GameplayModuleHost
        HoroRuntimeUiPaintHost HoroRenderExternalImagesInterface HoroEngine::RenderNull HoroEngine::Platform Catch2::Catch2)
add_test(NAME HoroGameplayRuntimeUiSdkContract COMMAND ${CMAKE_COMMAND}
    "-DSDK_DIR=${HORO_GAMEPLAY_SDK_PACKAGE_DIR}"
    "-DFIXTURE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/gameplay_runtime_ui_sdk"
    "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/runtime_ui_sdk_contract"
    "-DHOST_CONSUMER=$<TARGET_FILE:HoroGameplayRuntimeUiSdkHostConsumer>"
    "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
    "-DCMAKE_LINKER=${CMAKE_LINKER}"
    "-DCMAKE_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}"
    "-DCMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}"
    "-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
    "-DGENERATOR=${CMAKE_GENERATOR}"
    "-DGENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
    "-DGENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
    "-DBUILD_CONFIG=$<CONFIG>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/GameplayRuntimeUiSdkContract.cmake")
set_tests_properties(HoroGameplayRuntimeUiSdkContract PROPERTIES LABELS "gameplay;runtime_ui;sdk;headless" RUN_SERIAL TRUE TIMEOUT 120)
add_executable(HoroEditorShaderHostCatalogTests unit/application/VerifiedShaderHostCatalogTests.cpp)
target_compile_features(HoroEditorShaderHostCatalogTests PRIVATE cxx_std_20)
target_link_libraries(HoroEditorShaderHostCatalogTests PRIVATE HoroEditorShaderCookHostInternal MbedTLS::mbedcrypto)
horo_register_catch_test(HoroEditorShaderHostCatalogTests LABELS "unit;application;shader;security;headless")
add_test(NAME HoroEditorUiPaintShaderCookContract
    COMMAND ${CMAKE_COMMAND} "-DCOOK=$<TARGET_FILE:HoroEditorUiPaintShaderCook>"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/ui-paint-cook-contract" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/UiPaintCookContract.cmake")
set_tests_properties(HoroEditorUiPaintShaderCookContract PROPERTIES LABELS "application;shader;headless" RUN_SERIAL TRUE TIMEOUT 15)

add_executable(HoroRuntimeUiPaintHostTests
        unit/application/RuntimeUiPaintHostTests.cpp
        unit/application/RuntimeUiPaintHostOutputTests.cpp
        unit/application/RuntimeUiPaintProjectSourceTests.cpp
        unit/application/RuntimeUiPaintShaderPackageTests.cpp
        unit/runtime/ui/UiHotReloadTestFixture.cpp
        unit/runtime/renderer/RenderFrontendTestSupport.cpp
        support/AllocationProbe.cpp)
target_compile_features(HoroRuntimeUiPaintHostTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiPaintHostTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/helpers" "${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/ui")
target_link_libraries(HoroRuntimeUiPaintHostTests PRIVATE HoroRuntimeUiPaintHost HoroUiPaintShaderPackage HoroEditorSceneProductHost
        HoroRenderExternalImagesInterface HoroEngine::RenderNull HoroEngine::Platform)
horo_register_catch_test(HoroRuntimeUiPaintHostTests LABELS "unit;application;runtime_ui;headless")
add_executable(HoroLuaReplicationPublicHeaderConsumer support/LuaReplicationPublicHeaderConsumer.cpp)
target_compile_features(HoroLuaReplicationPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroLuaReplicationPublicHeaderConsumer PRIVATE HoroEngine::GameplayLua)
add_test(NAME HoroLuaReplicationPublicHeaderConsumer COMMAND HoroLuaReplicationPublicHeaderConsumer)
set_tests_properties(HoroLuaReplicationPublicHeaderConsumer PROPERTIES LABELS "unit;gameplay;headless")

# Only the declared gameplay dependency closure is visible; no root includes or concrete backend targets.
add_executable(HoroGameplayReplicationPublicHeaderConsumer support/GameplayReplicationPublicHeaderConsumer.cpp)
target_compile_features(HoroGameplayReplicationPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroGameplayReplicationPublicHeaderConsumer PRIVATE HoroEngine::GameplayLua)
add_test(NAME HoroGameplayReplicationPublicHeaderConsumer COMMAND HoroGameplayReplicationPublicHeaderConsumer)
set_tests_properties(HoroGameplayReplicationPublicHeaderConsumer PROPERTIES LABELS "unit;gameplay;headless;public_headers")

add_executable(HoroLuaBehaviorTests
        unit/gameplay/LuaBehaviorTests.cpp
        unit/gameplay/LuaReplicationTests.cpp
)
target_include_directories(HoroLuaBehaviorTests PRIVATE "${PROJECT_SOURCE_DIR}/tests/helpers")
target_compile_features(HoroLuaBehaviorTests PRIVATE cxx_std_20)
target_link_libraries(HoroLuaBehaviorTests PRIVATE HoroEngine::GameplayLua)
add_executable(HoroEditorPlaySessionControllerTests
        unit/editor/EditorPlaySessionControllerTests.cpp
)
set_property(SOURCE unit/editor/EditorPlaySessionControllerTests.cpp APPEND PROPERTY
    COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/bigobj>")
target_sources(HoroEditorPlaySessionControllerTests PRIVATE unit/editor/EditorCharacterSceneProductTests.cpp
        unit/editor/EditorPrefabProductTests.cpp)
target_include_directories(HoroEditorPlaySessionControllerTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/integration/gameplay
        ${CMAKE_CURRENT_SOURCE_DIR}/unit/application
        ${CMAKE_CURRENT_SOURCE_DIR}/support
        ${PROJECT_SOURCE_DIR}/src/runtime/assets/cooker/builtin)
target_compile_definitions(HoroEditorPlaySessionControllerTests PRIVATE
        HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>
        HORO_TEST_NAVIGATION_NATIVE=$<BOOL:${HORO_BUILD_NAVIGATION_RECAST_DETOUR}>)
target_link_libraries(HoroEditorPlaySessionControllerTests PRIVATE HoroEditorPlayXrHostInterface HoroEngine::EditorRenderExtraction HoroEditorSceneProductHost
        HoroEngine::PhysicsTriggerVolumeHost nlohmann_json::nlohmann_json miniz)
target_compile_features(HoroEditorPlaySessionControllerTests PRIVATE cxx_std_20)
target_compile_definitions(HoroEditorPlaySessionControllerTests PRIVATE
    HORO_TEST_AI_MODULE_PATH="$<TARGET_FILE:HoroTestAiGameModule>"
    HORO_TEST_AI_MODULE_REVISION_PATH="${HORO_TEST_AI_MODULE_REVISION_FILE}")
add_dependencies(HoroEditorPlaySessionControllerTests HoroTestAiGameModule)
target_link_libraries(HoroEditorPlaySessionControllerTests PRIVATE HoroEngine::EditorServices HoroEngine::GameplayAccessibility)
target_link_libraries(HoroEditorPlaySessionControllerTests PRIVATE HoroEngine::ProjectSurfaceSettings HoroEngine::ProjectSettings
        HoroEngine::NavigationApi HoroEngine::DecisionCookHost)
if(HORO_BUILD_NAVIGATION_RECAST_DETOUR)
    target_link_libraries(HoroEditorPlaySessionControllerTests PRIVATE HoroEngine::NavigationRecastDetour)
endif()
if(HORO_BUILD_PHYSICS_NATIVE)
    target_include_directories(HoroEditorPlaySessionControllerTests PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/integration/network ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/networking)
    target_link_libraries(HoroEditorPlaySessionControllerTests PRIVATE
            HoroNetworkProductHost HoroNetworkModeHostInternal HoroEngine::NetworkTransportNull)
endif()
add_executable(HoroEditorAnimationProductTests
        support/AllocationProbe.cpp unit/editor/EditorAnimationSceneProductTests.cpp)
target_compile_features(HoroEditorAnimationProductTests PRIVATE cxx_std_20)
target_include_directories(HoroEditorAnimationProductTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/support ${CMAKE_CURRENT_SOURCE_DIR}/unit/application
        ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/animation ${PROJECT_SOURCE_DIR}/src/runtime/assets/cooker/builtin)
target_link_libraries(HoroEditorAnimationProductTests PRIVATE
        HoroEditorSceneProductHost HoroEditorTestInternals HoroEngine::EditorServices HoroEngine::EditorRenderExtraction
        HoroEngine::PrefabCookHost HoroEngine::AnimationAssetCook HoroEngine::AnimationGraphSourceCodec HoroEngine::GameplayAnimationApi
        HoroEngine::Runtime
        HoroEngine::Platform HoroEngine::PlatformImmutableFileStorage Threads::Threads nlohmann_json::nlohmann_json miniz)
horo_register_catch_test(HoroEditorAnimationProductTests LABELS "integration;editor;animation;headless;product")
add_executable(HoroUpdateExperienceSessionTests
        unit/editor/UpdateExperienceSessionTests.cpp
)
target_compile_features(HoroUpdateExperienceSessionTests PRIVATE cxx_std_20)
target_link_libraries(HoroUpdateExperienceSessionTests PRIVATE HoroEngine::EditorModel)
add_executable(HoroConfiguredEditorUpdateBackendTests
        unit/editor/ConfiguredEditorUpdateBackendTests.cpp
        unit/editor/ConfiguredEditorUpdateManifestSourceTests.cpp
        unit/editor/ConfiguredEditorUpdateManifestTlsTests.cpp
        ${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/ConfiguredEditorUpdateBackend.cpp
        ${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/ConfiguredEditorUpdateManifestSource.cpp
)
target_compile_features(HoroConfiguredEditorUpdateBackendTests PRIVATE cxx_std_20)
target_include_directories(HoroConfiguredEditorUpdateBackendTests PRIVATE ${PROJECT_SOURCE_DIR}/apps ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(HoroConfiguredEditorUpdateBackendTests PRIVATE HoroEngine::EditorModel HoroEngine::UpdateDiscovery
        HoroEngine::UpdateDownload HoroEngine::Platform CURL::libcurl)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(OpenSSL REQUIRED COMPONENTS SSL)
    target_link_libraries(HoroConfiguredEditorUpdateBackendTests PRIVATE OpenSSL::SSL)
endif()
horo_register_catch_test(HoroConfiguredEditorUpdateBackendTests LABELS "editor;update;headless")
add_executable(HoroProjectGameplayRegistryTests
        unit/editor/ProjectGameplayRegistryTests.cpp
)
target_include_directories(HoroProjectGameplayRegistryTests PRIVATE "${PROJECT_SOURCE_DIR}/tests/helpers")
target_compile_features(HoroProjectGameplayRegistryTests PRIVATE cxx_std_20)
target_compile_definitions(HoroProjectGameplayRegistryTests PRIVATE
        HORO_TEST_GAME_MODULE_PATH="$<TARGET_FILE:HoroTestGameModule>"
        HORO_TEST_GAME_MODULE_REVISION_PATH="${HORO_TEST_GAME_MODULE_REVISION_FILE}"
)
target_link_libraries(HoroProjectGameplayRegistryTests PRIVATE HoroEngine::EditorServices HoroEngine::Platform)
add_dependencies(HoroProjectGameplayRegistryTests HoroTestGameModule)
add_executable(HoroSceneMathTests
        unit/foundation/SceneMathTests.cpp
)
target_compile_features(HoroSceneMathTests PRIVATE cxx_std_20)
target_link_libraries(HoroSceneMathTests PRIVATE HoroEngine::Foundation)
add_executable(HoroFoundationStringTests
        unit/foundation/StringTests.cpp
)
target_compile_features(HoroFoundationStringTests PRIVATE cxx_std_20)
target_link_libraries(HoroFoundationStringTests PRIVATE HoroEngine::Foundation)
add_executable(HoroFoundationSha256Tests
        unit/foundation/Sha256Tests.cpp
)
target_compile_features(HoroFoundationSha256Tests PRIVATE cxx_std_20)
target_link_libraries(HoroFoundationSha256Tests PRIVATE HoroEngine::Foundation)
add_executable(HoroFoundationJsonTests unit/foundation/JsonParseGuardTests.cpp)
target_compile_features(HoroFoundationJsonTests PRIVATE cxx_std_20)
target_link_libraries(HoroFoundationJsonTests PRIVATE HoroFoundationJsonInternal)
horo_register_catch_test(HoroFoundationJsonTests LABELS "unit;foundation;json;headless")
add_executable(HoroStructuredLogStoreTests
        unit/foundation/StructuredLogStoreTests.cpp
)
target_compile_features(HoroStructuredLogStoreTests PRIVATE cxx_std_20)
target_link_libraries(HoroStructuredLogStoreTests PRIVATE HoroEngine::Foundation Threads::Threads)
add_executable(HoroObservabilityTests
        unit/foundation/ObservabilityTests.cpp
        unit/foundation/TelemetryContractTests.cpp
)
target_compile_features(HoroObservabilityTests PRIVATE cxx_std_20)
target_link_libraries(HoroObservabilityTests PRIVATE HoroEngine::Foundation Threads::Threads miniz)
add_executable(HoroHostObservabilityTests
        unit/application/HostObservabilityTests.cpp
)
target_compile_features(HoroHostObservabilityTests PRIVATE cxx_std_20)
target_link_libraries(HoroHostObservabilityTests PRIVATE HoroEngine::Application Threads::Threads)
add_executable(HoroSaveTelemetryDisabledBenchmark benchmarks/SaveTelemetryDisabledBenchmark.cpp)
target_compile_features(HoroSaveTelemetryDisabledBenchmark PRIVATE cxx_std_20)
target_link_libraries(HoroSaveTelemetryDisabledBenchmark PRIVATE HoroEngine::Runtime)
add_test(NAME HoroSaveTelemetryDisabledBenchmark COMMAND HoroSaveTelemetryDisabledBenchmark)
set_tests_properties(HoroSaveTelemetryDisabledBenchmark PROPERTIES LABELS "unit;save;telemetry;benchmark")
add_executable(HoroTelemetryFastPathBenchmark
        benchmarks/TelemetryFastPathBenchmark.cpp
)
target_compile_features(HoroTelemetryFastPathBenchmark PRIVATE cxx_std_20)
target_link_libraries(HoroTelemetryFastPathBenchmark PRIVATE HoroEngine::Foundation Threads::Threads)
add_test(NAME HoroTelemetryFastPathBenchmark COMMAND HoroTelemetryFastPathBenchmark)
set_tests_properties(HoroTelemetryFastPathBenchmark PROPERTIES LABELS "native;benchmark;observability")
add_executable(HoroActivityStoreTests
        unit/foundation/ActivityStoreTests.cpp
)
target_compile_features(HoroActivityStoreTests PRIVATE cxx_std_20)
target_link_libraries(HoroActivityStoreTests PRIVATE HoroEngine::Foundation Threads::Threads)

add_executable(HoroPrimitiveMeshTests
        unit/runtime/scene/PrimitiveMeshTests.cpp
)
find_package(Threads REQUIRED)
target_compile_features(HoroPrimitiveMeshTests PRIVATE cxx_std_20)
target_link_libraries(HoroPrimitiveMeshTests PRIVATE HoroEngine::SceneModel Threads::Threads)
if (HORO_BUILD_EDITOR_GUI)
    add_executable(HoroEditorWelcomeControllerTests
            unit/editor/WelcomeControllerTests.cpp
            unit/editor/WelcomeProjectListTests.cpp
    )

    target_compile_features(HoroEditorWelcomeControllerTests PRIVATE cxx_std_20)
    target_include_directories(HoroEditorWelcomeControllerTests PRIVATE ${PROJECT_SOURCE_DIR}/tests ${PROJECT_SOURCE_DIR}/src)
    target_link_libraries(HoroEditorWelcomeControllerTests
            PRIVATE
            HoroEngine::EditorServices
            HoroEngine::Gui
            HoroThirdParty::ImGui
    )
endif ()
add_executable(HoroEditorModalHostTests
        unit/editor/EditorModalHostTests.cpp
)

target_compile_features(HoroEditorModalHostTests PRIVATE cxx_std_20)
target_link_libraries(HoroEditorModalHostTests
        PRIVATE
        HoroEngine::EditorServices
)
if (HORO_BUILD_EDITOR_GUI)
    add_executable(HoroGuiScreenHostLifecycleTests
            unit/editor/GuiScreenHostLifecycleTests.cpp
    )
    target_compile_features(HoroGuiScreenHostLifecycleTests PRIVATE cxx_std_20)
    target_link_libraries(HoroGuiScreenHostLifecycleTests PRIVATE HoroEngine::Gui HoroEngine::Extensions HoroEngine::Platform)
    target_include_directories(HoroGuiScreenHostLifecycleTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support ${PROJECT_SOURCE_DIR}/tests/helpers)
    add_dependencies(HoroGuiScreenHostLifecycleTests HoroTestGameModule)
    target_compile_definitions(HoroGuiScreenHostLifecycleTests PRIVATE
        HORO_TEST_GAME_MODULE_PATH="$<TARGET_FILE:HoroTestGameModule>"
        HORO_TEST_GAME_MODULE_REVISION_PATH="${HORO_TEST_GAME_MODULE_REVISION_FILE}")

    add_executable(HoroSettingsModalLifecycleTests
            unit/editor/SettingsModalLifecycleTests.cpp
    )
    target_compile_features(HoroSettingsModalLifecycleTests PRIVATE cxx_std_20)
    target_include_directories(HoroSettingsModalLifecycleTests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
    target_link_libraries(HoroSettingsModalLifecycleTests
            PRIVATE
            HoroEngine::Gui
            HoroEngine::EditorServices
    )
    add_executable(HoroEditorPresentationTests
            unit/editor/PrefabSettingsPresentationTests.cpp
            unit/editor/CollisionSettingsPresentationTests.cpp
            unit/editor/SettingsModalPresentationTests.cpp
            unit/editor/ProjectConfigurationPresentationTests.cpp
            unit/editor/NavigationDefinitionPresentationTests.cpp
            unit/editor/NavigationPolicyPresentationTests.cpp
            unit/editor/ProjectCreationViewPresentationTests.cpp
            unit/editor/GameplayBehaviorModalPresentationTests.cpp
            unit/editor/AssetImportModalPresentationTests.cpp
            unit/editor/AssetImportSourcePreviewTests.cpp
            unit/editor/ScreenViewPresentationTests.cpp
            unit/editor/EditorThemeBehaviorTests.cpp
            unit/editor/AccessibilityContrastPanelTests.cpp
            unit/editor/InputMappingAccessibilityTests.cpp
            unit/editor/InputGyroscopeEditorTests.cpp
            unit/editor/EditorGuiCompositionTests.cpp
    )
    target_compile_features(HoroEditorPresentationTests PRIVATE cxx_std_20)
    target_include_directories(HoroEditorPresentationTests PRIVATE
            ${PROJECT_SOURCE_DIR}/src
            ${PROJECT_SOURCE_DIR}/tests
    )
    target_link_libraries(HoroEditorPresentationTests
            PRIVATE
            HoroEngine::Gui
            HoroEngine::VisualAccessibility
            HoroEngine::GameplayAccessibility
            HoroEngine::EditorServices
            HoroEngine::Extensions
            HoroThirdParty::ImGui
    )
    add_executable(HoroEditorThemeLiveReloadTests unit/editor/EditorThemeBehaviorTests.cpp)
    target_compile_features(HoroEditorThemeLiveReloadTests PRIVATE cxx_std_20)
    target_include_directories(HoroEditorThemeLiveReloadTests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
    target_link_libraries(HoroEditorThemeLiveReloadTests PRIVATE HoroEngine::Gui HoroEngine::EditorServices Catch2::Catch2WithMain)
    add_test(NAME HoroEditorThemeLiveReloadTests COMMAND HoroEditorThemeLiveReloadTests)
    set_tests_properties(HoroEditorThemeLiveReloadTests PROPERTIES LABELS "unit;editor;headless;theme")
    add_executable(HoroGuiLiveReloadDispatchTests unit/editor/GuiLiveReloadDispatchTests.cpp)
    target_compile_features(HoroGuiLiveReloadDispatchTests PRIVATE cxx_std_20)
    target_link_libraries(HoroGuiLiveReloadDispatchTests PRIVATE HoroEngine::EditorServices Catch2::Catch2WithMain)
    add_test(NAME HoroGuiLiveReloadDispatchTests COMMAND HoroGuiLiveReloadDispatchTests)
    set_tests_properties(HoroGuiLiveReloadDispatchTests PROPERTIES LABELS "unit;editor;development")
    add_executable(HoroEditorGuiLiveReloadHostTests unit/editor/EditorGuiLiveReloadHostTests.cpp)
    target_link_libraries(HoroEditorGuiLiveReloadHostTests PRIVATE Catch2::Catch2WithMain)
    horo_attach_gui_live_host(HoroEditorGuiLiveReloadHostTests)
    add_test(NAME HoroEditorGuiLiveReloadHostTests COMMAND HoroEditorGuiLiveReloadHostTests)
    set_tests_properties(HoroEditorGuiLiveReloadHostTests PROPERTIES LABELS "unit;editor;development" TIMEOUT 120)
    if(HORO_EDITOR_LIVE_UI)
        get_target_property(HORO_RCCPP_ROOT HoroThirdPartyRccpp HORO_RCCPP_ROOT)
        set(HORO_GUI_LIVE_DIR "${PROJECT_BINARY_DIR}/gui-live")
        add_executable(HoroEditorGuiLiveReloadTests unit/editor/EditorGuiLiveReloadTests.cpp)
        target_compile_features(HoroEditorGuiLiveReloadTests PRIVATE cxx_std_20)
        target_include_directories(HoroEditorGuiLiveReloadTests PRIVATE "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/tests")
        target_include_directories(HoroEditorGuiLiveReloadTests SYSTEM PRIVATE "${HORO_RCCPP_ROOT}/RuntimeCompiler" "${HORO_RCCPP_ROOT}/RuntimeObjectSystem")
        target_link_libraries(HoroEditorGuiLiveReloadTests PRIVATE HoroEngine::Gui HoroGuiLiveReloadInternal HoroThirdPartyRccpp Catch2::Catch2WithMain)
        target_compile_definitions(HoroEditorGuiLiveReloadTests PRIVATE
            HORO_TEST_WELCOME_SOURCE="${PROJECT_SOURCE_DIR}/src/editor/screens/welcome/WelcomeView.cpp"
            HORO_TEST_SHARED_UI_SOURCE="${PROJECT_SOURCE_DIR}/src/editor/design_system/components/EditorUiComponents.cpp"
            HORO_TEST_WELCOME_WRAPPER="${HORO_GUI_LIVE_DIR}/GuiLive_Welcome.cpp")
        horo_attach_gui_live_host(HoroEditorGuiLiveReloadTests)
        add_test(NAME HoroEditorGuiLiveReloadTests COMMAND HoroEditorGuiLiveReloadTests)
        set_tests_properties(HoroEditorGuiLiveReloadTests PROPERTIES LABELS "unit;editor;development;ci-windows" TIMEOUT 1200)
        if(APPLE)
            add_executable(HoroRccppMacTransportTests unit/editor/RccppMacTransportTests.cpp)
            target_compile_features(HoroRccppMacTransportTests PRIVATE cxx_std_20)
            target_include_directories(HoroRccppMacTransportTests PRIVATE
                "${HORO_RCCPP_ROOT}/RuntimeCompiler" "${HORO_RCCPP_ROOT}/RuntimeObjectSystem")
            target_compile_definitions(HoroRccppMacTransportTests PRIVATE
                HORO_GUI_LIVE_COMPILER="${CMAKE_CXX_COMPILER}"
                HORO_TEST_LIVE_HEADER_DIRECTORY="${HORO_TARGET_INCLUDE_ROOT}/HoroEditorServices/public"
                HORO_TEST_LIVE_BRIDGE_DIRECTORY="${PROJECT_SOURCE_DIR}/src/editor/development/live_reload/rccpp")
            target_link_options(HoroRccppMacTransportTests PRIVATE "LINKER:-export_dynamic")
            target_link_libraries(HoroRccppMacTransportTests PRIVATE
                HoroThirdPartyRccpp HoroGuiLiveReloadInternal HoroEngine::EditorServices Catch2::Catch2WithMain)
            add_test(NAME HoroRccppMacTransportTests COMMAND HoroRccppMacTransportTests)
            set_tests_properties(HoroRccppMacTransportTests PROPERTIES LABELS "unit;editor;development;macos" TIMEOUT 120)
            set_tests_properties(HoroEditorGuiLiveReloadTests PROPERTIES LABELS "unit;editor;development;macos")
        endif()
    endif()
    add_executable(HoroAssetImportModalLifecycleTests
            unit/editor/AssetImportModalLifecycleTests.cpp
    )
    target_compile_features(HoroAssetImportModalLifecycleTests PRIVATE cxx_std_20)
    target_link_libraries(HoroAssetImportModalLifecycleTests
            PRIVATE
            HoroEngine::ProjectAssetImportApplication
            HoroEngine::Gui
            HoroEngine::EditorServices
            HoroEngine::Assets
            HoroEngine::Foundation
    )
endif ()
add_executable(HoroEditorLocalizationServiceTests
        support/AllocationProbe.cpp
        unit/editor/BlackboardLocalizationTests.cpp
        unit/editor/GuiLocalizationScopeTests.cpp
        unit/editor/LocalizationServiceTests.cpp
        unit/editor/UiInspectorLocalizationTests.cpp
        unit/editor/NavigationInspectorLocalizationTests.cpp
        unit/editor/PhysicsInspectorLocalizationTests.cpp
        unit/editor/WorldSourceLocalizationTests.cpp
)

target_compile_features(HoroEditorLocalizationServiceTests PRIVATE cxx_std_20)
target_link_libraries(HoroEditorLocalizationServiceTests
        PRIVATE
        HoroEngine::EditorServices
)
add_executable(HoroProjectCreationControllerTests
        unit/editor/ProjectCreationControllerTests.cpp
)

target_compile_features(HoroProjectCreationControllerTests PRIVATE cxx_std_20)
target_link_libraries(HoroProjectCreationControllerTests
        PRIVATE
        HoroEngine::EditorServices
)
add_executable(HoroRendererAvailabilityTests
        unit/editor/RendererAvailabilityTests.cpp
)
target_compile_features(HoroRendererAvailabilityTests PRIVATE cxx_std_20)
target_link_libraries(HoroRendererAvailabilityTests PRIVATE HoroEngine::EditorServices)
add_executable(HoroProjectMetadataTests
        unit/editor/ProjectMetadataTests.cpp
)
target_compile_features(HoroProjectMetadataTests PRIVATE cxx_std_20)
target_link_libraries(HoroProjectMetadataTests PRIVATE HoroEngine::EditorServices)
add_executable(HoroProjectCompatibilityTests
        unit/application/ProjectCompatibilityTests.cpp
        unit/application/ProjectSourceDocumentTests.cpp
)
target_compile_features(HoroProjectCompatibilityTests PRIVATE cxx_std_20)
target_link_libraries(HoroProjectCompatibilityTests PRIVATE HoroEngine::ProjectSettings nlohmann_json::nlohmann_json)
add_executable(HoroReleaseVersionTests
        unit/application/ReleaseVersionTests.cpp
)
target_compile_features(HoroReleaseVersionTests PRIVATE cxx_std_20)
target_link_libraries(HoroReleaseVersionTests PRIVATE HoroEngine::Application)
add_executable(HoroDistributionModelTests
        unit/application/DistributionModelTests.cpp
)
target_compile_features(HoroDistributionModelTests PRIVATE cxx_std_20)
target_link_libraries(HoroDistributionModelTests PRIVATE HoroEngine::Application)
add_executable(HoroReleaseProfileTests
        unit/application/ReleaseProfileTests.cpp
)
target_compile_features(HoroReleaseProfileTests PRIVATE cxx_std_20)
target_link_libraries(HoroReleaseProfileTests PRIVATE HoroEngine::Application nlohmann_json::nlohmann_json)
add_executable(HoroReleasePreflightTests
        unit/application/ReleasePreflightTests.cpp
)
target_compile_features(HoroReleasePreflightTests PRIVATE cxx_std_20)
target_link_libraries(HoroReleasePreflightTests PRIVATE HoroEngine::Application nlohmann_json::nlohmann_json)
add_executable(HoroReleasePipelineExecutorTests
        unit/application/ReleasePipelineExecutorTests.cpp
)
add_executable(HoroReleaseArtifactManifestTests
        unit/application/ReleaseArtifactManifestTests.cpp
)
target_compile_features(HoroReleaseArtifactManifestTests PRIVATE cxx_std_20)
target_link_libraries(HoroReleaseArtifactManifestTests PRIVATE HoroEngine::Application)
horo_register_catch_test(HoroReleaseArtifactManifestTests LABELS "release;manifest;headless")

add_executable(HoroUpdateManifestTests unit/application/UpdateManifestTests.cpp)
target_compile_features(HoroUpdateManifestTests PRIVATE cxx_std_20)
target_link_libraries(HoroUpdateManifestTests PRIVATE HoroEngine::UpdateManifest nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroUpdateManifestTests LABELS "release;update;headless")

add_executable(HoroUpdateDiscoveryTests unit/application/UpdateDiscoveryTests.cpp)
target_compile_features(HoroUpdateDiscoveryTests PRIVATE cxx_std_20)
target_link_libraries(HoroUpdateDiscoveryTests PRIVATE HoroEngine::UpdateDiscovery)
horo_register_catch_test(HoroUpdateDiscoveryTests LABELS "release;update;headless")

add_executable(HoroUpdateTransferTests unit/application/UpdateTransferTests.cpp unit/application/UpdateFileDeltaTests.cpp)
target_compile_features(HoroUpdateTransferTests PRIVATE cxx_std_20)
target_link_libraries(HoroUpdateTransferTests PRIVATE HoroEngine::UpdateTransfer HoroEngine::Platform)
horo_register_catch_test(HoroUpdateTransferTests LABELS "release;update;headless")
add_executable(HoroUpdateDownloadTests unit/application/UpdateDownloadTests.cpp unit/application/UpdateDeltaStagingTests.cpp)
target_compile_features(HoroUpdateDownloadTests PRIVATE cxx_std_20)
target_link_libraries(HoroUpdateDownloadTests PRIVATE HoroEngine::UpdateDownload miniz)
horo_register_catch_test(HoroUpdateDownloadTests LABELS "release;update;headless")

add_executable(HoroUpdateOfflineSourceTests unit/application/UpdateOfflineSourceTests.cpp)
target_compile_features(HoroUpdateOfflineSourceTests PRIVATE cxx_std_20)
target_link_libraries(HoroUpdateOfflineSourceTests PRIVATE HoroEngine::UpdateOfflineSource HoroEngine::UpdateActivation miniz)
horo_register_catch_test(HoroUpdateOfflineSourceTests LABELS "release;update;headless")

add_executable(HoroUpdateActivationTests unit/application/UpdateActivationTests.cpp unit/application/UpdateRetentionTests.cpp
        unit/application/UpdateProductProcessTests.cpp)
target_compile_features(HoroUpdateActivationTests PRIVATE cxx_std_20)
target_link_libraries(HoroUpdateActivationTests PRIVATE HoroEngine::UpdateActivation miniz)
horo_register_catch_test(HoroUpdateActivationTests LABELS "release;update;headless")

add_executable(HoroUpdateTarGzipIndexTests unit/application/UpdateTarGzipIndexTests.cpp)
target_compile_features(HoroUpdateTarGzipIndexTests PRIVATE cxx_std_20)
target_link_libraries(HoroUpdateTarGzipIndexTests PRIVATE HoroEngine::UpdateDownload miniz)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_libraries(HoroUpdateTarGzipIndexTests PRIVATE HoroEngine::UpdateActivation)
endif()
horo_register_catch_test(HoroUpdateTarGzipIndexTests LABELS "release;update;headless")

add_executable(HoroUserStateMigrationTests unit/application/UserStateMigrationTests.cpp)
target_compile_features(HoroUserStateMigrationTests PRIVATE cxx_std_20)
target_link_libraries(HoroUserStateMigrationTests PRIVATE HoroEngine::UserStateMigration)
horo_register_catch_test(HoroUserStateMigrationTests LABELS "release;update;headless")

add_executable(HoroEditorUserStateMigrationTests unit/application/EditorUserStateMigrationTests.cpp
        ${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/EditorUserStateMigration.cpp)
target_compile_features(HoroEditorUserStateMigrationTests PRIVATE cxx_std_20)
target_include_directories(HoroEditorUserStateMigrationTests PRIVATE ${PROJECT_SOURCE_DIR}/apps/HoroEditor/app)
target_link_libraries(HoroEditorUserStateMigrationTests PRIVATE HoroEngine::UserStateMigration nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroEditorUserStateMigrationTests LABELS "release;update;headless")

add_executable(HoroUpdateZipPackageProducerTests unit/application/UpdateZipPackageProducerTests.cpp)
target_compile_features(HoroUpdateZipPackageProducerTests PRIVATE cxx_std_20)
target_link_libraries(HoroUpdateZipPackageProducerTests PRIVATE HoroEngine::UpdateDownload miniz)
if(CMAKE_SYSTEM_NAME STREQUAL "Windows" OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    target_link_libraries(HoroUpdateZipPackageProducerTests PRIVATE HoroEngine::UpdateActivation)
endif()
horo_register_catch_test(HoroUpdateZipPackageProducerTests LABELS "release;update;package;headless")
add_executable(HoroUpdateHttpResponseTests unit/application/UpdateHttpResponseTests.cpp
        ${PROJECT_SOURCE_DIR}/src/application/release/UpdateHttpResponse.cpp)
target_compile_features(HoroUpdateHttpResponseTests PRIVATE cxx_std_20)
target_include_directories(HoroUpdateHttpResponseTests PRIVATE ${PROJECT_SOURCE_DIR}/src/application/release)
target_link_libraries(HoroUpdateHttpResponseTests PRIVATE HoroEngine::UpdateTransfer)
horo_register_catch_test(HoroUpdateHttpResponseTests LABELS "release;update;headless")
find_program(HORO_TEST_OPENSSL_EXECUTABLE openssl)
if(Python3_Interpreter_FOUND AND HORO_TEST_OPENSSL_EXECUTABLE)
    add_executable(HoroNpcDialogueHttpsClient integration/NpcDialogueHttpsClient.cpp)
    target_compile_features(HoroNpcDialogueHttpsClient PRIVATE cxx_std_20)
    target_link_libraries(HoroNpcDialogueHttpsClient PRIVATE HoroNpcDialogueHttpsHostInternal HoroNpcDialogueScenePresentationInternal)
    add_test(NAME HoroNpcDialogueHttpsIntegration COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/integration/npc_dialogue_https_server.py" "$<TARGET_FILE:HoroNpcDialogueHttpsClient>")
    set_tests_properties(HoroNpcDialogueHttpsIntegration PROPERTIES LABELS "ai;integration" TIMEOUT 30)

    add_executable(HoroUpdateHttpsClient integration/UpdateHttpsClient.cpp)
    target_compile_features(HoroUpdateHttpsClient PRIVATE cxx_std_20)
    target_link_libraries(HoroUpdateHttpsClient PRIVATE HoroEngine::UpdateDownload)
    add_test(NAME HoroUpdateHttpsIntegration COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/integration/update_https_server.py" "$<TARGET_FILE:HoroUpdateHttpsClient>")
    set_tests_properties(HoroUpdateHttpsIntegration PROPERTIES LABELS "release;update;integration" TIMEOUT 60)
endif()

add_executable(HoroReleaseChecksumsTests
        unit/application/ReleaseChecksumsTests.cpp)
target_compile_features(HoroReleaseChecksumsTests PRIVATE cxx_std_20)
target_link_libraries(HoroReleaseChecksumsTests PRIVATE HoroEngine::Application)
horo_register_catch_test(HoroReleaseChecksumsTests LABELS "release;checksums;headless")

add_executable(HoroReleaseSigningBoundaryTests
        unit/application/ReleaseSigningBoundaryTests.cpp)
target_compile_features(HoroReleaseSigningBoundaryTests PRIVATE cxx_std_20)
target_link_libraries(HoroReleaseSigningBoundaryTests PRIVATE HoroEngine::Application nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroReleaseSigningBoundaryTests LABELS "release;signing;headless")

add_executable(HoroReleaseCandidateVerificationTests
        unit/application/ReleaseCandidateVerificationTests.cpp)
target_compile_features(HoroReleaseCandidateVerificationTests PRIVATE cxx_std_20)
target_link_libraries(HoroReleaseCandidateVerificationTests PRIVATE HoroEngine::Application)
horo_register_catch_test(HoroReleaseCandidateVerificationTests LABELS "release;verification;headless")

add_executable(HoroReleasePublicationTests
        unit/application/ReleasePublicationTests.cpp)
target_compile_features(HoroReleasePublicationTests PRIVATE cxx_std_20)
target_link_libraries(HoroReleasePublicationTests PRIVATE HoroEngine::Application nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroReleasePublicationTests LABELS "release;publication;headless")

add_executable(HoroGitHubReleasePublicationTests
        unit/application/GitHubReleasePublicationTests.cpp)
target_compile_features(HoroGitHubReleasePublicationTests PRIVATE cxx_std_20)
target_include_directories(HoroGitHubReleasePublicationTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroGitHubReleasePublicationTests PRIVATE HoroEngine::ReleaseGitHub nlohmann_json::nlohmann_json
    HoroReleaseManifestSignatureHostInternal HoroHostSignatureDocuments HoroEngine::Security MbedTLS::mbedcrypto)
horo_register_catch_test(HoroGitHubReleasePublicationTests LABELS "release;github;headless")

add_executable(HoroGitHubReleaseCliClientTests unit/application/GitHubReleaseCliClientTests.cpp)
target_compile_features(HoroGitHubReleaseCliClientTests PRIVATE cxx_std_20)
target_link_libraries(HoroGitHubReleaseCliClientTests PRIVATE HoroEngine::ReleaseGitHubCli nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroGitHubReleaseCliClientTests LABELS "release;github;headless")

add_executable(HoroReleaseBuildProvenanceTests
        unit/application/ReleaseBuildProvenanceTests.cpp)
target_compile_features(HoroReleaseBuildProvenanceTests PRIVATE cxx_std_20)
target_link_libraries(HoroReleaseBuildProvenanceTests PRIVATE HoroEngine::Application)
horo_register_catch_test(HoroReleaseBuildProvenanceTests LABELS "release;provenance;headless")

add_executable(HoroReleasePackageProducerTests
        unit/application/ReleasePackageProducerTests.cpp)
target_compile_features(HoroReleasePackageProducerTests PRIVATE cxx_std_20)
target_link_libraries(HoroReleasePackageProducerTests PRIVATE HoroEngine::Application)
horo_register_catch_test(HoroReleasePackageProducerTests LABELS "release;package;headless")

add_executable(HoroReleaseCandidatePublisherTests
        unit/application/ReleaseCandidatePublisherTests.cpp)
target_compile_features(HoroReleaseCandidatePublisherTests PRIVATE cxx_std_20)
target_include_directories(HoroReleaseCandidatePublisherTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroReleaseCandidatePublisherTests PRIVATE HoroEngine::ReleaseProcess nlohmann_json::nlohmann_json
    HoroReleaseManifestSignatureHostInternal HoroHostSignatureDocuments HoroEngine::Security MbedTLS::mbedcrypto)
horo_register_catch_test(HoroReleaseCandidatePublisherTests LABELS "release;staging;headless")
target_compile_features(HoroReleasePipelineExecutorTests PRIVATE cxx_std_20)
target_link_libraries(HoroReleasePipelineExecutorTests PRIVATE HoroEngine::Application nlohmann_json::nlohmann_json)
add_executable(HoroReleaseServiceTests
        unit/application/ReleaseServiceTests.cpp
        unit/application/ReleaseRunHistoryTests.cpp
)
target_compile_features(HoroReleaseServiceTests PRIVATE cxx_std_20)
target_link_libraries(HoroReleaseServiceTests PRIVATE HoroEngine::ReleaseService HoroEngine::Platform nlohmann_json::nlohmann_json)
add_executable(HoroReleaseTargetMatrixTests
        unit/application/ReleaseTargetMatrixTests.cpp
)
target_compile_features(HoroReleaseTargetMatrixTests PRIVATE cxx_std_20)
target_link_libraries(HoroReleaseTargetMatrixTests PRIVATE HoroEngine::Application nlohmann_json::nlohmann_json)
add_executable(HoroReleaseJobTrackerTests
        unit/application/ReleaseJobTrackerTests.cpp
)
target_compile_features(HoroReleaseJobTrackerTests PRIVATE cxx_std_20)
target_link_libraries(HoroReleaseJobTrackerTests PRIVATE HoroEngine::Application)
add_executable(HoroReleaseProcessTests
        unit/application/ReleaseProcessTests.cpp
)
target_compile_features(HoroReleaseProcessTests PRIVATE cxx_std_20)
target_link_libraries(HoroReleaseProcessTests PRIVATE HoroEngine::ReleaseProcess)
add_executable(HoroProjectMigrationTests
        unit/application/ProjectMigrationTests.cpp
        unit/application/ProjectMigrationEntropyTests.cpp
        unit/application/PlatformServicesAdoptionTests.cpp
        unit/application/ProjectMigrationUnitFixture.h
        unit/application/ProjectMigrationCatalogTests.cpp
        unit/application/ProjectAuthoringMigrationTests.cpp
)
target_compile_features(HoroProjectMigrationTests PRIVATE cxx_std_20)
target_link_libraries(HoroProjectMigrationTests PRIVATE HoroEngine::ProjectMigrations HoroEngine::Security
        HoroEngine::NetworkApi HoroEngine::NavigationApi HoroEngine::PlatformServicesAuthoring
        HoroEngine::ProjectSurfaceSettings nlohmann_json::nlohmann_json)
add_executable(HoroProjectMigrationTransactionTests
        unit/editor/ProjectMigrationTransactionTests.cpp
        unit/editor/ProjectMutationAdmissionTests.cpp
        unit/editor/PlatformServicesMigrationTransactionTests.cpp
)
target_compile_features(HoroProjectMigrationTransactionTests PRIVATE cxx_std_20)
target_link_libraries(HoroProjectMigrationTransactionTests PRIVATE
        HoroEngine::EditorServices HoroEngine::ProjectMigrations HoroEngine::PlatformServicesAuthoring
        HoroEngine::ProjectSurfaceSettings HoroEngine::Security nlohmann_json::nlohmann_json)
add_executable(HoroProjectOpenServiceTests
        unit/editor/ProjectOpenServiceTests.cpp
        unit/editor/ProjectOpenPlatformServicesTests.cpp
)
target_compile_features(HoroProjectOpenServiceTests PRIVATE cxx_std_20)
target_link_libraries(HoroProjectOpenServiceTests PRIVATE
        HoroEngine::EditorServices HoroEngine::ProjectMigrations HoroEngine::Security nlohmann_json::nlohmann_json)

add_executable(HoroProjectIntegrityValidatorServiceTests
        unit/editor/ProjectIntegrityValidatorServiceTests.cpp
)
target_compile_features(HoroProjectIntegrityValidatorServiceTests PRIVATE cxx_std_20)
target_link_libraries(HoroProjectIntegrityValidatorServiceTests PRIVATE
        HoroEngine::EditorServices)
add_executable(HoroProjectMigrationIntegrationTests
        integration/project/ProjectMigrationIntegrationTests.cpp
        helpers/project_migration/ProjectMigrationTestFixture.cpp
        helpers/project_migration/ProjectMigrationTestFixture.h
)
target_compile_features(HoroProjectMigrationIntegrationTests PRIVATE cxx_std_20)
target_include_directories(HoroProjectMigrationIntegrationTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/helpers/project_migration)
target_link_libraries(HoroProjectMigrationIntegrationTests PRIVATE
        HoroEngine::EditorServices HoroEngine::ProjectMigrations HoroEngine::NavigationApi
        HoroEngine::PlatformServicesAuthoring HoroEngine::ProjectSurfaceSettings HoroEngine::Security nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroProjectMigrationIntegrationTests
        LABELS "migration")
add_executable(HoroRecentProjectInspectionServiceTests
        unit/editor/RecentProjectInspectionServiceTests.cpp
)
target_compile_features(HoroRecentProjectInspectionServiceTests PRIVATE cxx_std_20)
target_link_libraries(HoroRecentProjectInspectionServiceTests PRIVATE
        HoroEngine::EditorServices HoroEngine::ProjectMigrations)
add_executable(HoroProjectCreationServiceTests
        unit/editor/ProjectCreationServiceTests.cpp
        unit/editor/ProjectCreationPublicationTests.cpp
)

target_compile_features(HoroProjectCreationServiceTests PRIVATE cxx_std_20)
target_link_libraries(HoroProjectCreationServiceTests
        PRIVATE
        HoroEngine::EditorServices
        HoroEngine::Security
        HoroEngine::PlatformServicesAuthoring
        HoroEngine::Platform
)
add_executable(HoroProjectAssetRegistrySourceTests unit/application/ProjectAssetRegistrySourceTests.cpp)
target_compile_features(HoroProjectAssetRegistrySourceTests PRIVATE cxx_std_20)
target_include_directories(HoroProjectAssetRegistrySourceTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroProjectAssetRegistrySourceTests PRIVATE Catch2::Catch2WithMain
        HoroEngine::ProjectAssetRegistrySource HoroEngine::PlatformProjectReadFiles)
horo_register_catch_test(HoroProjectAssetRegistrySourceTests LABELS "unit;project;headless;ci-windows;sonar-coverage")

add_executable(HoroNavigationPrimitiveGeometryTests unit/application/navigation/NavigationPrimitiveGeometryTests.cpp)
target_compile_features(HoroNavigationPrimitiveGeometryTests PRIVATE cxx_std_20)
target_link_libraries(HoroNavigationPrimitiveGeometryTests PRIVATE Catch2::Catch2WithMain HoroEngine::NavigationBakeAutomation)
horo_register_catch_test(HoroNavigationPrimitiveGeometryTests LABELS "unit;navigation;headless;ci-windows;sonar-coverage")

add_executable(HoroNavigationProjectBakeInputTests unit/application/navigation/NavigationProjectBakeInputTests.cpp)
target_compile_features(HoroNavigationProjectBakeInputTests PRIVATE cxx_std_20)
target_include_directories(HoroNavigationProjectBakeInputTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroNavigationProjectBakeInputTests PRIVATE Catch2::Catch2WithMain
        HoroEngine::NavigationBakeAutomation HoroEngine::PlatformProjectReadFiles)
horo_register_catch_test(HoroNavigationProjectBakeInputTests LABELS "unit;navigation;headless;ci-windows;sonar-coverage")

add_executable(HoroNavigationSceneBakeGeometryTests unit/application/navigation/NavigationSceneBakeGeometryTests.cpp)
target_compile_features(HoroNavigationSceneBakeGeometryTests PRIVATE cxx_std_20)
target_include_directories(HoroNavigationSceneBakeGeometryTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroNavigationSceneBakeGeometryTests PRIVATE Catch2::Catch2WithMain HoroEngine::NavigationBakeAutomation)
horo_register_catch_test(HoroNavigationSceneBakeGeometryTests LABELS "unit;navigation;headless;ci-windows;sonar-coverage")

add_executable(HoroNavigationRegionGeometryTests unit/application/navigation/NavigationRegionGeometryTests.cpp)
target_compile_features(HoroNavigationRegionGeometryTests PRIVATE cxx_std_20)
target_include_directories(HoroNavigationRegionGeometryTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroNavigationRegionGeometryTests PRIVATE Catch2::Catch2WithMain HoroEngine::NavigationBakeAutomation
        HoroEngine::PlatformProjectReadFiles)
horo_register_catch_test(HoroNavigationRegionGeometryTests LABELS "unit;navigation;headless;ci-windows;sonar-coverage")

add_executable(HoroNavigationProjectBakeSourceTests unit/application/navigation/NavigationProjectBakeSourceTests.cpp)
target_compile_features(HoroNavigationProjectBakeSourceTests PRIVATE cxx_std_20)
target_include_directories(HoroNavigationProjectBakeSourceTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroNavigationProjectBakeSourceTests PRIVATE Catch2::Catch2WithMain
        HoroEngine::NavigationBakeAutomation HoroEngine::PlatformProjectReadFiles)
horo_register_catch_test(HoroNavigationProjectBakeSourceTests LABELS "unit;navigation;headless;ci-windows;sonar-coverage")

add_executable(HoroProjectCollisionSettingsTests
        unit/editor/ProjectCollisionSettingsTests.cpp
        unit/editor/CollisionProjectSettingsSessionTests.cpp
        unit/editor/CollisionReferenceReviewTests.cpp
        unit/editor/CharacterCollisionReferenceTests.cpp
        unit/editor/CollisionInventoryFreshnessTests.cpp
        unit/editor/NativeAssetRegistrySourceTests.cpp
        unit/editor/CollisionSceneParserFailureTests.cpp
        unit/editor/CollisionStorePublicationTests.cpp
        support/AllocationProbe.cpp)
target_compile_features(HoroProjectCollisionSettingsTests PRIVATE cxx_std_20)
target_include_directories(HoroProjectCollisionSettingsTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroProjectCollisionSettingsTests PRIVATE Catch2::Catch2WithMain
        HoroEngine::ProjectCollisionSettings HoroEngine::EditorServices HoroEngine::SceneSource
        HoroEngine::PlatformProjectReadFiles nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroProjectCollisionSettingsTests LABELS "unit;project;physics;headless;ci-windows;sonar-coverage")
add_executable(HoroCollisionSettingsPublicConsumer support/CollisionSettingsPublicConsumer.cpp)
target_compile_features(HoroCollisionSettingsPublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroCollisionSettingsPublicConsumer PRIVATE HoroEngine::ProjectCollisionSettings HoroEngine::EditorServices)
add_test(NAME HoroCollisionSettingsPublicConsumer COMMAND HoroCollisionSettingsPublicConsumer)
set_tests_properties(HoroCollisionSettingsPublicConsumer PROPERTIES LABELS "unit;project;physics;headless;ci-windows;sonar-coverage")
add_executable(HoroNavigationProjectSettingsTests
        unit/editor/NavigationProjectSettingsTests.cpp
        unit/editor/NavigationProjectSettingsSessionTests.cpp
        unit/editor/NavigationSettingsWorkflowTests.cpp
        unit/editor/NavigationSourceWorkflowTests.cpp
        support/AllocationProbe.cpp)
target_compile_features(HoroNavigationProjectSettingsTests PRIVATE cxx_std_20)
target_include_directories(HoroNavigationProjectSettingsTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroNavigationProjectSettingsTests PRIVATE Catch2::Catch2WithMain
        HoroEngine::EditorServices HoroEngine::ProjectSettings HoroEngine::NavigationApi nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroNavigationProjectSettingsTests LABELS "unit;editor;navigation;headless;ci-navigation")

add_executable(HoroPrefabProjectSettingsTests unit/editor/PrefabProjectSettingsTests.cpp
    unit/application/PrefabProjectSettingsHostTests.cpp)
target_compile_features(HoroPrefabProjectSettingsTests PRIVATE cxx_std_20)
target_include_directories(HoroPrefabProjectSettingsTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroPrefabProjectSettingsTests PRIVATE HoroEngine::EditorServices HoroEngine::PrefabProjectSettings)
target_link_libraries(HoroPrefabProjectSettingsTests PRIVATE HoroNetworkProductHost)
horo_register_catch_test(HoroPrefabProjectSettingsTests LABELS "unit;editor;prefab;headless")
add_executable(HoroPrefabProjectSettingsPublicConsumer support/PrefabProjectSettingsPublicConsumer.cpp)
target_compile_features(HoroPrefabProjectSettingsPublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabProjectSettingsPublicConsumer PRIVATE HoroEngine::EditorServices HoroEngine::PrefabProjectSettings)
add_test(NAME HoroPrefabProjectSettingsPublicConsumer COMMAND HoroPrefabProjectSettingsPublicConsumer)
set_tests_properties(HoroPrefabProjectSettingsPublicConsumer PROPERTIES LABELS "unit;prefab;public_headers;headless")
add_executable(HoroNavigationProjectSettingsPublicConsumer support/NavigationProjectSettingsPublicConsumer.cpp)
target_compile_features(HoroNavigationProjectSettingsPublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroNavigationProjectSettingsPublicConsumer PRIVATE
        HoroEngine::EditorServices HoroEngine::ProjectSettings HoroEngine::NavigationApi)
add_test(NAME HoroNavigationProjectSettingsPublicConsumer COMMAND HoroNavigationProjectSettingsPublicConsumer)
set_tests_properties(HoroNavigationProjectSettingsPublicConsumer PROPERTIES LABELS "unit;editor;navigation;headless;ci-navigation;ci-windows")

add_executable(HoroEditorSettingsStoreTests
        unit/editor/EditorSettingsStoreTests.cpp
        unit/editor/ConfigurationSettingsSessionTests.cpp
)

target_compile_features(HoroEditorSettingsStoreTests PRIVATE cxx_std_20)
# White-box keymap tests access only the owning input implementation directory.
target_include_directories(HoroEditorSettingsStoreTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/editor/input
        ${PROJECT_SOURCE_DIR}/tests
)
target_link_libraries(HoroEditorSettingsStoreTests
        PRIVATE
        HoroEngine::EditorServices
        HoroEngine::RuntimeConsole
        nlohmann_json::nlohmann_json
)
add_executable(HoroWorkspaceLayoutTests
        unit/editor/WorkspaceLayoutTests.cpp
)
target_compile_features(HoroWorkspaceLayoutTests PRIVATE cxx_std_20)
target_link_libraries(HoroWorkspaceLayoutTests PRIVATE HoroEngine::EditorServices)
add_executable(HoroWorkspacePanelHostTests
        unit/editor/WorkspacePanelHostTests.cpp
)
target_link_libraries(HoroWorkspacePanelHostTests PRIVATE HoroEngine::EditorServices)
add_executable(HoroEditorSurfaceIdentityTests
        unit/editor/EditorSurfaceIdentityTests.cpp
)
target_compile_features(HoroEditorSurfaceIdentityTests PRIVATE cxx_std_20)
target_link_libraries(HoroEditorSurfaceIdentityTests PRIVATE HoroEngine::WorkspaceCommandContracts)
add_executable(HoroSourceFileOpenServiceTests
        unit/editor/SourceFileOpenServiceTests.cpp
        unit/editor/SourceDocumentServiceTests.cpp
        unit/editor/SourceDocumentSaveTests.cpp
        unit/editor/SequenceDocumentTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroSourceFileOpenServiceTests PRIVATE cxx_std_20)
target_link_libraries(HoroSourceFileOpenServiceTests PRIVATE HoroEngine::EditorServices)
add_library(HoroSourceDocumentPublicHeaderConsumer OBJECT support/SourceDocumentPublicContract.cpp)
target_compile_features(HoroSourceDocumentPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroSourceDocumentPublicHeaderConsumer PRIVATE HoroEngine::EditorServices)
target_sources(HoroSourceFileOpenServiceTests PRIVATE $<TARGET_OBJECTS:HoroSourceDocumentPublicHeaderConsumer>)
if (Python3_Interpreter_FOUND AND NOT CMAKE_CROSSCOMPILING)
    add_test(NAME HoroSourceFileOpenServiceTests::InterruptionRecovery
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/python/source_save_interruption_fixture.py"
            "$<TARGET_FILE:HoroSourceFileOpenServiceTests>" "$<TARGET_FILE_DIR:HoroSourceFileOpenServiceTests>")
    set_tests_properties(HoroSourceFileOpenServiceTests::InterruptionRecovery PROPERTIES
        LABELS "unit;editor;source;headless;ci-windows" TIMEOUT 60)
endif ()
add_executable(HoroProposedChangeSetTests
    unit/editor/ProposedChangeSetTests.cpp
    unit/editor/WorkspaceEditPlanTests.cpp)
target_link_libraries(HoroProposedChangeSetTests PRIVATE HoroEngine::EditorServices HoroEngine::Security nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroProposedChangeSetTests LABELS "unit;editor;proposal;headless")

add_executable(HoroLanguageServerTestChild helpers/editor/LspFixture.cpp)
target_link_libraries(HoroLanguageServerTestChild PRIVATE HoroEditorLanguageProtocolInternal)

add_executable(HoroSourceLanguageSessionTests
        unit/editor/ClangdProviderTests.cpp
        unit/editor/HoroScriptSyntaxTests.cpp
        unit/editor/LspConnectionTests.cpp
        unit/editor/LspProcessTests.cpp
        unit/editor/LspResultProjectionTests.cpp
        unit/editor/ProjectLanguageWorkspaceTests.cpp
        unit/editor/SourceLanguageSessionTests.cpp)
target_link_libraries(HoroSourceLanguageSessionTests PRIVATE HoroEngine::EditorServices HoroEditorLanguageProtocolInternal)
target_compile_definitions(HoroSourceLanguageSessionTests PRIVATE HORO_LANGUAGE_SERVER_CHILD="$<TARGET_FILE:HoroLanguageServerTestChild>")
add_dependencies(HoroSourceLanguageSessionTests HoroLanguageServerTestChild)
horo_register_catch_test(HoroSourceLanguageSessionTests LABELS "unit;editor;source;headless")

add_executable(HoroEditorLanguageProtocolTests
        unit/editor/LspLifecycleTests.cpp
        unit/editor/LspProtocolTests.cpp)
target_link_libraries(HoroEditorLanguageProtocolTests PRIVATE HoroEditorLanguageProtocolInternal)
horo_register_catch_test(HoroEditorLanguageProtocolTests LABELS "unit;editor;source;headless")

add_executable(HoroUiCanvasDocumentTests
        unit/editor/UiInspectorDraftTests.cpp
        unit/editor/UiCanvasInspectorCommandTests.cpp
        unit/editor/UiInspectorResourcesTests.cpp
        unit/editor/UiCanvasPreviewTests.cpp
        unit/editor/UiCanvasHierarchyTests.cpp
        unit/editor/UiCanvasDocumentTests.cpp
)
add_library(HoroUiInspectorResourcesPublicHeaderConsumer OBJECT support/UiInspectorResourcesPublicContract.cpp)
target_compile_features(HoroUiInspectorResourcesPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroUiInspectorResourcesPublicHeaderConsumer PRIVATE HoroEngine::EditorServices)
target_sources(HoroUiCanvasDocumentTests PRIVATE $<TARGET_OBJECTS:HoroUiInspectorResourcesPublicHeaderConsumer>)
target_compile_features(HoroUiCanvasDocumentTests PRIVATE cxx_std_20)
target_link_libraries(HoroUiCanvasDocumentTests PRIVATE HoroUiInspectorInternal)
target_link_libraries(HoroUiCanvasDocumentTests PRIVATE HoroEngine::EditorServices nlohmann_json::nlohmann_json)
add_executable(HoroUiStyleWorkspaceTests unit/application/UiStyleWorkspaceTests.cpp)
target_include_directories(HoroUiStyleWorkspaceTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroUiStyleWorkspaceTests PRIVATE HoroEditorUiStyleHostInternal HoroUiInspectorInternal nlohmann_json::nlohmann_json)
add_library(HoroUiStyleAssetPublicHeaderConsumer OBJECT support/UiStyleAssetPublicContract.cpp)
target_compile_features(HoroUiStyleAssetPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroUiStyleAssetPublicHeaderConsumer PRIVATE HoroEngine::UiStyleWorkspaceApplication)
target_sources(HoroUiStyleWorkspaceTests PRIVATE $<TARGET_OBJECTS:HoroUiStyleAssetPublicHeaderConsumer>)
horo_register_catch_test(HoroUiStyleWorkspaceTests LABELS "unit;runtime_ui;assets;headless")

add_executable(HoroWorkspaceLayoutPersistenceTests
        unit/editor/WorkspaceSurfacePublicationTests.cpp
        unit/editor/WorkspaceLayoutPersistenceTests.cpp
        support/AllocationProbe.cpp
)
target_link_libraries(HoroWorkspaceLayoutPersistenceTests PRIVATE HoroEngine::EditorServices)
add_library(HoroWorkspaceRecoveryPublicHeaderConsumer OBJECT support/WorkspaceRecoveryPublicContract.cpp)
target_compile_features(HoroWorkspaceRecoveryPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroWorkspaceRecoveryPublicHeaderConsumer PRIVATE HoroEngine::EditorServices HoroEngine::Extensions)
target_sources(HoroWorkspaceLayoutPersistenceTests PRIVATE $<TARGET_OBJECTS:HoroWorkspaceRecoveryPublicHeaderConsumer>)

add_executable(HoroActivityBarLayoutTests
        unit/editor/ActivityBarLayoutTests.cpp
)
target_compile_features(HoroActivityBarLayoutTests PRIVATE cxx_std_20)
target_link_libraries(HoroActivityBarLayoutTests PRIVATE HoroEngine::EditorServices)
add_executable(HoroWorkspaceSplitterInteractionTests
        unit/editor/WorkspaceSplitterInteractionTests.cpp
)
target_compile_features(HoroWorkspaceSplitterInteractionTests PRIVATE cxx_std_20)
target_include_directories(HoroWorkspaceSplitterInteractionTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace
)
target_link_libraries(HoroWorkspaceSplitterInteractionTests PRIVATE HoroEngine::EditorServices)
if (HORO_BUILD_EDITOR_GUI)
    add_executable(HoroEditorWorkspaceControllerTests
            support/AllocationProbe.cpp
            unit/editor/EditorWorkspaceControllerTests.cpp
            unit/editor/WorldSourceControllerTests.cpp
            unit/editor/EditorWorkspaceWorldResidencyTests.cpp
            unit/editor/WorldLayerWorkspaceControllerTests.cpp
            unit/editor/EditorWorkspaceControllerPersistenceTests.cpp
            unit/editor/EditorWorkspacePlaySaveRecoveryTests.cpp
            unit/editor/EditorPlaySaveNativeTests.cpp
            unit/editor/EditorWorkspaceControllerCollisionTests.cpp
            unit/editor/EditorWorkspaceControllerContentBrowserTests.cpp
            unit/editor/EditorWorkspaceControllerDockingTests.cpp
            unit/editor/EditorWorkspaceControllerInspectorTests.cpp
            unit/editor/EditorInspectorControllerTests.cpp
            unit/editor/EditorWorkspaceAudioPreviewTests.cpp
            ${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/EditorAudioPreviewHost.cpp
            ${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/EditorAudioPreviewDecode.cpp
            ${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/EditorAudioPreviewPreparation.cpp
            unit/editor/EditorWorkspaceControllerPhysicsTests.cpp
            unit/editor/EditorWorkspaceControllerAssetMutationTests.cpp
            unit/editor/EditorWorkspaceControllerAssetTransferTests.cpp
            unit/editor/EditorWorkspaceControllerSourceNavigationTests.cpp
            unit/editor/EditorWorkspaceControllerPrefabTests.cpp
            unit/editor/EditorWorkspaceControllerPrefabAssetDropTests.cpp
            unit/editor/EditorWorkspaceControllerPrefabAuthoringTests.cpp
            unit/editor/EditorWorkspaceControllerPrefabCreationTests.cpp
            unit/editor/EditorWorkspaceControllerSequenceTests.cpp
            unit/editor/EditorWorkspaceControllerBlackboardTests.cpp
            unit/editor/EditorWorkspaceControllerEnvironmentQueryTests.cpp
            unit/editor/EditorWorkspaceControllerPCGTests.cpp
            unit/editor/EditorWorkspaceWorldBakeReplicationTests.cpp
            unit/editor/EditorWorkspaceWorldCompositionTests.cpp
            unit/editor/EditorWorkspaceStreamingMountTests.cpp
            unit/editor/WorkspaceReadSourcesTests.cpp
            unit/editor/EditorWorkspacePCGAuthoringTests.cpp
            unit/editor/EditorWorkspaceNavigationInspectorTests.cpp
            unit/editor/PCGPreviewWorkspaceTests.cpp

            unit/editor/EditorWorkspaceControllerNavigationSettingsTests.cpp
            unit/editor/EditorWorkspaceControllerFilesystemTestSupport.h
            unit/editor/EditorWorkspaceControllerPolicyTests.cpp
            unit/editor/EditorWorkspaceControllerPolicyTestSupport.h
            unit/editor/EditorWorkspaceControllerTransferPolicyTests.cpp
            unit/editor/EditorWorkspaceNativeGameplayReloadTests.cpp
    )

    target_include_directories(HoroEditorWorkspaceControllerTests PRIVATE
            "${PROJECT_SOURCE_DIR}/tests/helpers"
            "${PROJECT_SOURCE_DIR}/tests"
            "${PROJECT_SOURCE_DIR}/tests/support"
            "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app")
    target_compile_features(HoroEditorWorkspaceControllerTests PRIVATE cxx_std_20)
    # Unicode source fixtures must use the same source/execution encoding as the editor host.
    target_compile_options(HoroEditorWorkspaceControllerTests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)
    target_compile_definitions(HoroEditorWorkspaceControllerTests PRIVATE
            HORO_EDITOR_AUDIO_SDL3=0
            HORO_TEST_GAME_MODULE_PATH="$<TARGET_FILE:HoroTestGameModule>"
            HORO_TEST_GAME_MODULE_REVISION_PATH="${HORO_TEST_GAME_MODULE_REVISION_FILE}"
    )
    target_link_libraries(HoroEditorWorkspaceControllerTests PRIVATE HoroEngine::Gui nlohmann_json::nlohmann_json
        HoroAudioFrontendComposition HoroEngine::AudioImport HoroAudioNull HoroEngine::PlatformProjectReadFiles)
    target_link_libraries(HoroEditorWorkspaceControllerTests PRIVATE HoroEditorPlaySaveHostInternal HoroEngine::Platform)
    target_link_libraries(HoroEditorWorkspaceControllerTests PRIVATE HoroEngine::DecisionCookHost
        HoroEngine::AISceneIntegration HoroEngine::AISightIntegration)
    set_property(SOURCE unit/editor/EditorWorkspaceControllerBlackboardTests.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        HORO_TEST_AI_MODULE_PATH="$<TARGET_FILE:HoroTestAiGameModule>"
        HORO_TEST_AI_MODULE_REVISION_PATH="${HORO_TEST_AI_MODULE_REVISION_FILE}")
    set_property(SOURCE unit/editor/EditorWorkspaceControllerBlackboardTests.cpp APPEND PROPERTY
        COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/bigobj>")
    add_dependencies(HoroEditorWorkspaceControllerTests HoroTestGameModule HoroTestAiGameModule)
    add_executable(HoroCameraCutEditorIntegrationTests unit/runtime/cinematic/CameraCutEditorIntegrationTests.cpp)
    target_compile_features(HoroCameraCutEditorIntegrationTests PRIVATE cxx_std_20)
    target_include_directories(HoroCameraCutEditorIntegrationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(HoroCameraCutEditorIntegrationTests PRIVATE
        HoroEngine::Gui HoroEngine::AISceneIntegration HoroEngine::DecisionCookHost)
    horo_register_catch_test(HoroCameraCutEditorIntegrationTests LABELS "unit;cinematic;camera;editor;headless")
endif ()

add_executable(HoroGameplayBehaviorFilenameModalStateTests
        unit/editor/GameplayBehaviorFilenameModalStateTests.cpp
)
target_compile_features(HoroGameplayBehaviorFilenameModalStateTests PRIVATE cxx_std_20)
target_include_directories(HoroGameplayBehaviorFilenameModalStateTests PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(HoroGameplayBehaviorFilenameModalStateTests PRIVATE HoroEngine::EditorServices)

add_executable(HoroBuildReleaseModalSessionTests
        unit/editor/BuildReleaseModalSessionTests.cpp
)
target_compile_features(HoroBuildReleaseModalSessionTests PRIVATE cxx_std_20)
target_include_directories(HoroBuildReleaseModalSessionTests PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(HoroBuildReleaseModalSessionTests PRIVATE HoroEngine::EditorServices)

add_executable(HoroNotificationServiceTests
        unit/editor/NotificationServiceTests.cpp
)
target_compile_features(HoroNotificationServiceTests PRIVATE cxx_std_20)
target_link_libraries(HoroNotificationServiceTests PRIVATE HoroEngine::EditorServices)

add_executable(HoroEditorMenuModelTests
        unit/editor/EditorMenuModelTests.cpp
)

target_compile_features(HoroEditorMenuModelTests PRIVATE cxx_std_20)
target_include_directories(HoroEditorMenuModelTests PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(HoroEditorMenuModelTests PRIVATE HoroEngine::EditorServices)
add_executable(HoroEditorStatusBarModelTests
        unit/editor/EditorStatusBarModelTests.cpp
)

target_compile_features(HoroEditorStatusBarModelTests PRIVATE cxx_std_20)
target_link_libraries(HoroEditorStatusBarModelTests PRIVATE HoroEngine::EditorServices)
add_executable(HoroHierarchyModelTests
        unit/editor/HierarchyModelTests.cpp
)

target_compile_features(HoroHierarchyModelTests PRIVATE cxx_std_20)
target_link_libraries(HoroHierarchyModelTests PRIVATE HoroEngine::EditorServices)
add_executable(HoroEditorSelectionModelTests
        unit/editor/EditorSelectionModelTests.cpp
)

target_compile_features(HoroEditorSelectionModelTests PRIVATE cxx_std_20)
target_link_libraries(HoroEditorSelectionModelTests PRIVATE HoroEngine::EditorServices)
add_executable(HoroEditorViewportModelTests
        unit/editor/EditorViewportModelTests.cpp
)

target_compile_features(HoroEditorViewportModelTests PRIVATE cxx_std_20)
target_link_libraries(HoroEditorViewportModelTests PRIVATE HoroEngine::EditorServices)
if (HORO_BUILD_EDITOR_GUI)
    add_executable(HoroSourceEditorWidgetTests
        unit/editor/SourceEditorWidgetTests.cpp
        unit/editor/SourceEditorHighlightingTests.cpp
        unit/editor/SourceReviewOverlayTests.cpp
        unit/editor/SourceEditorSessionLifecycleTests.cpp
        unit/editor/SourceEditorWorkspaceInputTests.cpp)
    target_compile_features(HoroSourceEditorWidgetTests PRIVATE cxx_std_20)
    target_include_directories(HoroSourceEditorWidgetTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/editor/source_editor ${PROJECT_SOURCE_DIR}/tests)
    target_link_libraries(HoroSourceEditorWidgetTests PRIVATE HoroEngine::Gui HoroEngine::Platform HoroThirdParty::ImGui HoroThirdParty::Zep)
    target_link_libraries(HoroSourceEditorWidgetTests PRIVATE HoroEngine::AISceneIntegration HoroEngine::DecisionCookHost)
    # These ImGui-context cases require the GUI library but no display/backend. Native CI must execute them.
    horo_register_catch_test(HoroSourceEditorWidgetTests LABELS "unit;editor;source;headless;sonar-coverage")
    add_executable(HoroSourceSyntaxTests unit/editor/SourceSyntaxTests.cpp)
    target_compile_features(HoroSourceSyntaxTests PRIVATE cxx_std_20)
    target_link_libraries(HoroSourceSyntaxTests PRIVATE HoroEngine::Gui HoroEngine::EditorServices HoroThirdParty::ImGui)

    add_executable(HoroHierarchyPanelRenderTests
            unit/editor/HierarchyPanelRenderTests.cpp
    )

    target_compile_features(HoroHierarchyPanelRenderTests PRIVATE cxx_std_20)
    target_include_directories(HoroHierarchyPanelRenderTests PRIVATE
            ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace
    )
    target_sources(HoroHierarchyPanelRenderTests PRIVATE unit/editor/PrefabHierarchyPanelRenderTests.cpp
        unit/editor/PrefabCreationModalTests.cpp)
    target_compile_definitions(HoroHierarchyPanelRenderTests PRIVATE
            HORO_TEST_LOCALIZATION_DIR="${PROJECT_SOURCE_DIR}/assets/localization/editor")
    target_link_libraries(HoroHierarchyPanelRenderTests
            PRIVATE
            HoroEngine::Gui
            HoroThirdParty::ImGui
    )
    add_executable(HoroHierarchyEditSessionTests
            unit/editor/HierarchyEditSessionTests.cpp
            unit/editor/PrefabHierarchyEditSessionTests.cpp
            support/AllocationProbe.cpp
    )

    target_compile_features(HoroHierarchyEditSessionTests PRIVATE cxx_std_20)
    target_link_libraries(HoroHierarchyEditSessionTests
            PRIVATE
            HoroEngine::Gui
    )
    add_executable(HoroInspectorPanelRenderTests
            unit/editor/InspectorPanelRenderTests.cpp
            unit/editor/NavigationInspectorRenderTests.cpp
            unit/editor/PhysicsInspectorRenderTests.cpp
    )

    target_compile_features(HoroInspectorPanelRenderTests PRIVATE cxx_std_20)
    target_include_directories(HoroInspectorPanelRenderTests PRIVATE
            ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace
    )
    target_link_libraries(HoroInspectorPanelRenderTests
            PRIVATE
            HoroEngine::Gui
            HoroThirdParty::ImGui
    )
    add_executable(HoroInspectorEditSessionTests
            unit/editor/InspectorEditSessionTests.cpp
            unit/editor/InspectorCharacterEditSessionTests.cpp
            unit/editor/InspectorAudioComponentTests.cpp
            unit/editor/NavigationInspectorSessionTests.cpp
            unit/editor/PhysicsInspectorSessionTests.cpp
            unit/editor/AddComponentRegistryTests.cpp
            unit/editor/InspectorFieldSchemaTests.cpp
            unit/editor/UiInspectorWidgetsTests.cpp
    )

    target_link_libraries(HoroInspectorEditSessionTests PRIVATE HoroUiInspectorInternal HoroEditorUiStyleHostInternal nlohmann_json::nlohmann_json)
    target_include_directories(HoroInspectorEditSessionTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(HoroInspectorEditSessionTests PRIVATE cxx_std_20)
    target_include_directories(HoroInspectorEditSessionTests PRIVATE
            ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace
    )
    target_link_libraries(HoroInspectorEditSessionTests
            PRIVATE
            HoroEngine::Gui
            HoroEngine::AISceneIntegration
            HoroEngine::DecisionCookHost
    )
    add_executable(HoroEditorLocalAgentPanelRenderTests
        unit/editor/EditorLocalAgentPanelRenderTests.cpp
        unit/editor/SourceReviewConcurrencyTests.cpp
        support/AllocationProbe.cpp
        ../apps/HoroEditor/app/EditorLocalAgentPanel.cpp
        ../apps/HoroEditor/app/EditorCloudModelProfile.cpp
        ../apps/HoroEditor/app/EditorLocalAgentPatch.cpp
        ../apps/HoroEditor/app/EditorLocalAgentPatchCheckpoint.cpp
        ../apps/HoroEditor/app/EditorLocalAgentContext.cpp
        ../apps/HoroEditor/app/EditorLocalAgentHistory.cpp)
    target_include_directories(HoroEditorLocalAgentPanelRenderTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/src/editor/screens/workspace")
    target_link_libraries(HoroEditorLocalAgentPanelRenderTests PRIVATE
        HoroEngine::Gui HoroEngine::Platform HoroThirdParty::ImGui HoroEngine::AISceneIntegration HoroEngine::DecisionCookHost
        HoroMcpEditorAgentToolsInternal HoroEditorAgentHistoryInternal HoroEngine::ModelProviderAdapters HoroEngine::Assets)
    horo_register_catch_test(HoroEditorLocalAgentPanelRenderTests LABELS "unit;editor;agent;gui;headless")
    add_test(NAME HoroEditorLocalAgentDockHttpTests
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/python/model_provider_http_fixture.py"
                "$<TARGET_FILE:HoroEditorLocalAgentPanelRenderTests>" "$<TARGET_FILE_DIR:HoroEditorLocalAgentPanelRenderTests>")
    set_tests_properties(HoroEditorLocalAgentDockHttpTests PROPERTIES LABELS "unit;editor;agent;gui;headless" TIMEOUT 60)

    add_executable(HoroEditorMcpCommandPanelTests
        unit/editor/EditorMcpCommandPanelTests.cpp
        ../apps/HoroEditor/app/EditorMcpCommandPanel.cpp)
    target_include_directories(HoroEditorMcpCommandPanelTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/src/editor/screens/workspace")
    target_link_libraries(HoroEditorMcpCommandPanelTests PRIVATE HoroEngine::Gui HoroThirdParty::ImGui HoroMcpEditorCommandsInternal
        HoroWorkspaceLivePipeInternal HoroEngine::Platform HoroEngine::Security
        HoroEngine::AISceneIntegration HoroEngine::AISightIntegration HoroEngine::DecisionCookHost)
    if (WIN32)
        target_compile_definitions(HoroEditorMcpCommandPanelTests PRIVATE HORO_TEST_WORKSPACE_CLI="$<TARGET_FILE:horo-engine>")
        add_dependencies(HoroEditorMcpCommandPanelTests horo-engine)
    endif ()
    horo_register_catch_test(HoroEditorMcpCommandPanelTests LABELS "unit;editor;mcp;gui;headless")

    add_executable(HoroMcpAuditPaneTests unit/editor/McpAuditPaneTests.cpp)
    target_include_directories(HoroMcpAuditPaneTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(HoroMcpAuditPaneTests PRIVATE HoroEngine::Gui HoroThirdParty::ImGui)
    horo_register_catch_test(HoroMcpAuditPaneTests LABELS "unit;editor;mcp;gui;headless")

    add_executable(HoroGlobalDockPanelRenderTests
            unit/editor/GlobalDockBuildActiveRenderTests.cpp
            unit/editor/GlobalDockBuildOutputPaneTests.cpp
            unit/editor/GlobalDockBuildOutputToolbarRenderTests.cpp
            unit/editor/GlobalDockPanelRenderTests.cpp
            unit/editor/InputMappingPanelRenderTests.cpp
            unit/editor/FocusedPanelLifecycleTests.cpp
            unit/editor/WorldSourceViewportRenderTests.cpp
            unit/editor/PrefabAssetBrowserRenderTests.cpp
            unit/editor/GlobalDockNetworkPaneTests.cpp
            unit/editor/PlayTopologyModalTests.cpp
            unit/editor/BuildReleaseModalRenderTests.cpp
            unit/editor/NavigationBakeRenderTests.cpp
    )

    target_link_libraries(HoroGlobalDockPanelRenderTests PRIVATE HoroEngine::PlayTopologyApplication HoroEngine::Platform HoroEngine::PlatformServices)
    target_compile_features(HoroGlobalDockPanelRenderTests PRIVATE cxx_std_20)
    target_sources(HoroGlobalDockPanelRenderTests PRIVATE unit/editor/RenderGraphInspectionPaneTests.cpp
        ../apps/HoroEditor/app/RenderGraphInspectionPane.cpp)
    target_link_libraries(HoroGlobalDockPanelRenderTests PRIVATE HoroEngine::RenderApi HoroEngine::RenderFrontend)
    target_include_directories(HoroGlobalDockPanelRenderTests PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${PROJECT_SOURCE_DIR}/tests/support
            ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace
    )
    target_link_libraries(HoroGlobalDockPanelRenderTests
            PRIVATE
            HoroEngine::AISceneIntegration
            HoroEngine::DecisionCookHost
            HoroEngine::NetworkTransportNull
            HoroEngine::Gui
            HoroThirdParty::ImGui
    )
    add_executable(HoroAssetBrowserInteractionSessionTests
            unit/editor/AssetBrowserInteractionSessionTests.cpp
    )

    target_compile_features(
            HoroAssetBrowserInteractionSessionTests PRIVATE cxx_std_20
    )
    target_link_libraries(HoroAssetBrowserInteractionSessionTests
            PRIVATE
            HoroEngine::Gui
    )
    add_executable(HoroExtensionActivityViewTests
            unit/editor/ExtensionActivityViewTests.cpp
            unit/editor/EditorCustomizationIntegrationTests.cpp
            unit/editor/ExtensionRecoveryViewTests.cpp
            unit/editor/EditorPageViewTests.cpp
            unit/editor/EditorPageFileStoreTests.cpp
            unit/editor/EditorInspectorViewTests.cpp
            support/AllocationProbe.cpp)
    target_sources(HoroGuiPublicHeaderConsumer PRIVATE support/GuiScreenHostPublicContract.cpp)
    target_compile_features(HoroExtensionActivityViewTests PRIVATE cxx_std_20)
    target_include_directories(HoroExtensionActivityViewTests PRIVATE
            ${PROJECT_SOURCE_DIR}/tests/support ${PROJECT_SOURCE_DIR}/tests)
    target_link_libraries(HoroExtensionActivityViewTests
        PRIVATE HoroEngine::Gui HoroEngine::Extensions HoroEngine::AISceneIntegration HoroEngine::DecisionCookHost HoroThirdParty::ImGui)
    add_executable(HoroEditorUiComponentsRenderTests
            unit/editor/EditorUiComponentsRenderTests.cpp
            support/AllocationProbe.cpp
            unit/editor/GamePanelXrProjectionTests.cpp
            unit/editor/ActivityButtonIdentityTests.cpp
            unit/editor/SequenceTimelineRenderTests.cpp
            unit/editor/WorldLayerOutlinerRenderTests.cpp
            unit/editor/PCGAuthoringInspectorRenderTests.cpp
            unit/editor/DecisionGraphCanvasRenderTests.cpp
    )

    target_include_directories(HoroEditorUiComponentsRenderTests PRIVATE
            "${PROJECT_SOURCE_DIR}/tests"
            "${PROJECT_SOURCE_DIR}/src/editor/pcg"
            "${PROJECT_SOURCE_DIR}/src/editor/screens/workspace")
    target_compile_features(HoroEditorUiComponentsRenderTests PRIVATE cxx_std_20)
    target_include_directories(HoroEditorUiComponentsRenderTests PRIVATE ${PROJECT_SOURCE_DIR}/src)
    target_link_libraries(HoroEditorUiComponentsRenderTests
            PRIVATE
            HoroEngine::Gui
            HoroEditorRuntimeConsoleViewInternal
            HoroEngine::RuntimeScene
            HoroEngine::NetworkDebuggerApplication
            HoroEditorControlMetadataInternal
            HoroEngine::AISceneIntegration
            HoroThirdParty::ImGui
    )
    add_executable(HoroViewportPanelRenderTests
            benchmarks/editor/ViewportAgentFrameCost.cpp
            unit/editor/ViewportPanelRenderTests.cpp
            unit/editor/NavigationOverlayRenderTests.cpp
            unit/editor/ViewportOverlayRenderTests.cpp
            unit/editor/ColliderViewportRenderTests.cpp
            support/ViewportPanelRenderSupport.h
    )

    target_compile_features(HoroViewportPanelRenderTests PRIVATE cxx_std_20)
    target_include_directories(HoroViewportPanelRenderTests PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/support
            ${PROJECT_SOURCE_DIR}/src/editor/screens/workspace
            ${PROJECT_SOURCE_DIR}/tests/helpers
            ${PROJECT_SOURCE_DIR}/tests/support
    )
    target_link_libraries(HoroViewportPanelRenderTests
            PRIVATE
            HoroEngine::RenderFrontend
            HoroEngine::Gui
            HoroThirdParty::ImGui
    )
    add_executable(HoroTransformGizmoMathTests
            unit/editor/TransformGizmoMathTests.cpp
            unit/editor/TransformGizmoGeometryTests.cpp
    )
    target_compile_features(HoroTransformGizmoMathTests PRIVATE cxx_std_20)
    target_link_libraries(HoroTransformGizmoMathTests
            PRIVATE
            HoroEngine::Gui
    )
    horo_register_catch_test(HoroTransformGizmoMathTests
            LABELS "unit;editor;viewport;gizmo"
    )
endif ()

add_executable(HoroDataBusTests
        unit/foundation/DataBusTests.cpp
)

target_compile_features(HoroDataBusTests PRIVATE cxx_std_20)
target_link_libraries(HoroDataBusTests
        PRIVATE
        HoroEngine::EditorServices
)
add_executable(HoroFoundationResultTests
        unit/foundation/ResultTests.cpp
)

target_compile_features(HoroFoundationResultTests PRIVATE cxx_std_20)
target_link_libraries(HoroFoundationResultTests PRIVATE HoroEngine::Foundation)
target_include_directories(HoroFoundationResultTests PRIVATE "${PROJECT_SOURCE_DIR}/src/foundation/assertions")
add_executable(HoroHostErrorTranslationTests unit/hosts/ErrorTranslationTests.cpp)
target_link_libraries(HoroHostErrorTranslationTests PRIVATE HoroEngine::HostErrors nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroHostErrorTranslationTests LABELS "unit;hosts;headless")
add_executable(HoroHostErrorFixture unit/hosts/HostErrorFixture.cpp)
target_link_libraries(HoroHostErrorFixture PRIVATE HoroEngine::HostErrors nlohmann_json::nlohmann_json)
add_test(NAME HoroHostErrorPythonParity
    COMMAND "${CMAKE_COMMAND}"
            "-DHOST_ERROR_FIXTURE=$<TARGET_FILE:HoroHostErrorFixture>"
            "-DHOST_ERROR_PYTHON=${Python3_EXECUTABLE}"
            "-DHOST_ERROR_TEST=${PROJECT_SOURCE_DIR}/tests/python/host_error_parity.py"
            -P "${PROJECT_SOURCE_DIR}/tests/cmake/RunHostErrorPythonParity.cmake")
set_tests_properties(HoroHostErrorPythonParity PROPERTIES LABELS "integration;hosts;python;headless" TIMEOUT 45
    ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1;PYTHONUTF8=1")

add_executable(HoroCliCommandRegistryTests
        unit/cli/CliCommandRegistryTests.cpp
        unit/cli/CliDispatcherTests.cpp
        unit/cli/CliProgressLifecycleTests.cpp
        unit/cli/CliOptionParserTests.cpp
        unit/cli/CliOutputPresenterTests.cpp
)

add_test(NAME HoroCliHeadlessDependencyPolicy COMMAND "${CMAKE_COMMAND}"
    "-DHORO_ENGINE_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
    "-DHORO_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/cli_headless_policy"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RunCliHeadlessPolicyTest.cmake")
set_tests_properties(HoroCliHeadlessDependencyPolicy PROPERTIES LABELS "cli;cmake;headless" TIMEOUT 60)
target_compile_features(HoroCliCommandRegistryTests PRIVATE cxx_std_20)
target_compile_definitions(HoroCliCommandRegistryTests PRIVATE
    HORO_CLI_OUTPUT_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli/output-v1.json")
target_link_libraries(HoroCliCommandRegistryTests PRIVATE HoroEngine::CliHost HoroEngine::Platform nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroCliCommandRegistryTests LABELS "unit;cli;headless")

add_executable(HoroCliHostLifecycleTests unit/cli/CliHostProgressPumpTests.cpp
    "${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host/CliHostProgressPump.cpp")
target_compile_features(HoroCliHostLifecycleTests PRIVATE cxx_std_20)
target_include_directories(HoroCliHostLifecycleTests PRIVATE "${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host")
target_link_libraries(HoroCliHostLifecycleTests PRIVATE HoroEngine::CliHost Threads::Threads nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroCliHostLifecycleTests LABELS "unit;cli;headless;ci-windows;sonar-coverage")

add_executable(HoroMcpSessionTests
        unit/mcp/McpSessionTests.cpp
        unit/mcp/McpLocalTransportTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroMcpSessionTests PRIVATE cxx_std_20)
target_link_libraries(HoroMcpSessionTests PRIVATE HoroEngine::McpSession Threads::Threads)
horo_register_catch_test(HoroMcpSessionTests LABELS "unit;mcp;headless")

add_executable(HoroMcpRegistryTests unit/mcp/McpToolRegistryTests.cpp)
target_compile_features(HoroMcpRegistryTests PRIVATE cxx_std_20)
target_link_libraries(HoroMcpRegistryTests PRIVATE HoroEngine::McpRegistry Threads::Threads)
horo_register_catch_test(HoroMcpRegistryTests LABELS "unit;mcp;headless")

add_executable(HoroProjectCodeQueryTests unit/application/ProjectCodeQueryTests.cpp)
target_compile_features(HoroProjectCodeQueryTests PRIVATE cxx_std_20)
target_include_directories(HoroProjectCodeQueryTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroProjectCodeQueryTests PRIVATE HoroEngine::ProjectCodeQuery HoroEngine::PlatformProjectReadFiles)
horo_register_catch_test(HoroProjectCodeQueryTests LABELS "unit;application;code-query;headless")

add_executable(HoroProjectReadFilesTests unit/platform/ProjectReadFilesTests.cpp)
target_compile_features(HoroProjectReadFilesTests PRIVATE cxx_std_20)
target_include_directories(HoroProjectReadFilesTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroProjectReadFilesTests PRIVATE HoroProjectReadFilesTestingInternal HoroEngine::ProjectCodeQuery Threads::Threads)
horo_register_catch_test(HoroProjectReadFilesTests LABELS "unit;platform;code-query;headless")

add_executable(HoroMcpProjectCodeQueryTests unit/mcp/ProjectCodeQueryToolsTests.cpp)
target_compile_features(HoroMcpProjectCodeQueryTests PRIVATE cxx_std_20)
target_include_directories(HoroMcpProjectCodeQueryTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroMcpProjectCodeQueryTests PRIVATE HoroEngine::McpProjectCodeQuery HoroEngine::PlatformProjectReadFiles)
horo_register_catch_test(HoroMcpProjectCodeQueryTests LABELS "unit;mcp;code-query;headless")

if (TARGET HoroGui)
    add_executable(HoroMcpEditorSourceTests unit/editor/EditorSourceMcpToolsTests.cpp)
    target_compile_features(HoroMcpEditorSourceTests PRIVATE cxx_std_20)
    target_include_directories(HoroMcpEditorSourceTests PRIVATE "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(HoroMcpEditorSourceTests PRIVATE HoroEngine::Gui HoroEngine::EditorServices HoroMcpEditorCommandsInternal)
    horo_register_catch_test(HoroMcpEditorSourceTests LABELS "unit;editor;mcp;source")
endif ()

add_executable(HoroMcpEditorBuildTests unit/editor/EditorBuildMcpToolsTests.cpp)
target_compile_features(HoroMcpEditorBuildTests PRIVATE cxx_std_20)
target_link_libraries(HoroMcpEditorBuildTests PRIVATE HoroMcpEditorCommandsInternal)
horo_register_catch_test(HoroMcpEditorBuildTests LABELS "unit;editor;mcp;build")

add_executable(HoroMcpEditorTestTests unit/editor/EditorTestMcpToolsTests.cpp unit/editor/EditorInspectionTransportTests.cpp)
target_compile_features(HoroMcpEditorTestTests PRIVATE cxx_std_20)
target_compile_definitions(HoroMcpEditorTestTests PRIVATE HORO_EDITOR_TEST_CTEST="${CMAKE_CTEST_COMMAND}")
target_link_libraries(HoroMcpEditorTestTests PRIVATE HoroMcpEditorCommandsInternal HoroEngine::McpController HoroEngine::Platform HoroEngine::GameplayBuild)
horo_register_catch_test(HoroMcpEditorTestTests LABELS "unit;editor;mcp;gameplay-test")

add_executable(HoroSourceDocumentCodeQueryTests unit/editor/SourceDocumentCodeQueryTests.cpp)
target_compile_features(HoroSourceDocumentCodeQueryTests PRIVATE cxx_std_20)
target_include_directories(HoroSourceDocumentCodeQueryTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroSourceDocumentCodeQueryTests PRIVATE HoroEngine::SourceDocumentCodeQuery HoroEngine::PlatformProjectReadFiles)
horo_register_catch_test(HoroSourceDocumentCodeQueryTests LABELS "unit;editor;code-query;headless")

target_sources(HoroProjectCodeQueryPublicHeaderConsumer PRIVATE support/ProjectCodeQueryPublicContract.cpp)
target_link_libraries(HoroProjectCodeQueryPublicHeaderConsumer PRIVATE HoroEngine::McpProjectCodeQuery HoroEngine::PlatformProjectReadFiles)

add_executable(HoroMcpControllerTests
    unit/mcp/McpControllerTests.cpp
    unit/mcp/McpAuthorizationTests.cpp
)
target_compile_features(HoroMcpControllerTests PRIVATE cxx_std_20)
target_link_libraries(HoroMcpControllerTests PRIVATE HoroEngine::McpController Threads::Threads)
horo_register_catch_test(HoroMcpControllerTests LABELS "unit;mcp;headless")

add_executable(HoroFoundationErrorCodeRegistryTests
        unit/foundation/ErrorCodeRegistryTests.cpp
)

target_compile_features(HoroFoundationErrorCodeRegistryTests PRIVATE cxx_std_20)
target_link_libraries(HoroFoundationErrorCodeRegistryTests PRIVATE HoroEngine::Foundation)
add_executable(HoroFoundationModuleDescriptorTests
        unit/foundation/ModuleDescriptorTests.cpp
        unit/foundation/ModuleDescriptorGraphTests.cpp
)

target_compile_features(HoroFoundationModuleDescriptorTests PRIVATE cxx_std_20)
target_link_libraries(HoroFoundationModuleDescriptorTests PRIVATE HoroEngine::Foundation)

add_executable(HoroFoundationModuleHostCompositionTests
        unit/foundation/ModuleHostCompositionTests.cpp
        unit/foundation/ModuleHostLifecycleTests.cpp
)

target_compile_features(HoroFoundationModuleHostCompositionTests PRIVATE cxx_std_20)
target_link_libraries(HoroFoundationModuleHostCompositionTests PRIVATE HoroEngine::Foundation)
add_executable(HoroHostModuleCompositionTests
        unit/application/HostModuleCompositionTests.cpp
)
target_compile_features(HoroHostModuleCompositionTests PRIVATE cxx_std_20)
target_link_libraries(HoroHostModuleCompositionTests PRIVATE HoroHostModuleComposition)
add_executable(HoroFoundationPathsTimeHandlesTests
        unit/foundation/PathsTimeHandlesTests.cpp
)

target_compile_features(HoroFoundationPathsTimeHandlesTests PRIVATE cxx_std_20)
target_link_libraries(HoroFoundationPathsTimeHandlesTests PRIVATE HoroEngine::Foundation)
add_executable(HoroFoundationCancellationProgressTests
        unit/foundation/CancellationProgressTests.cpp
)

target_compile_features(HoroFoundationCancellationProgressTests PRIVATE cxx_std_20)
target_link_libraries(HoroFoundationCancellationProgressTests PRIVATE HoroEngine::Foundation)
add_executable(HoroFoundationConfigurationTests
        unit/foundation/ConfigurationTests.cpp
)

target_compile_features(HoroFoundationConfigurationTests PRIVATE cxx_std_20)
target_link_libraries(HoroFoundationConfigurationTests PRIVATE HoroEngine::Foundation)
add_executable(HoroFoundationDiagnosticsTests
        unit/foundation/DiagnosticsTests.cpp
)

target_compile_features(HoroFoundationDiagnosticsTests PRIVATE cxx_std_20)
target_link_libraries(HoroFoundationDiagnosticsTests PRIVATE HoroEngine::Foundation)
add_executable(HoroFoundationValidationResultTests
        unit/foundation/ValidationResultTests.cpp
)

target_compile_features(HoroFoundationValidationResultTests PRIVATE cxx_std_20)
target_link_libraries(HoroFoundationValidationResultTests PRIVATE HoroEngine::Foundation)
add_executable(HoroFoundationErrorDomainTests unit/foundation/FoundationErrorDomainTests.cpp)
target_compile_features(HoroFoundationErrorDomainTests PRIVATE cxx_std_20)
target_link_libraries(HoroFoundationErrorDomainTests PRIVATE HoroEngine::Foundation)
horo_register_catch_test(HoroFoundationErrorDomainTests LABELS "unit;foundation;headless;ci-windows;sonar-coverage")

add_executable(HoroOperationIdentityAllocationTests
        unit/foundation/OperationIdentityAllocationTests.cpp
        support/AllocationProbe.cpp
)
target_link_libraries(HoroOperationIdentityAllocationTests PRIVATE HoroEngine::Foundation Threads::Threads)
horo_register_catch_test(HoroOperationIdentityAllocationTests LABELS "unit;foundation;telemetry;headless;allocation")

add_executable(HoroFoundationJobSystemTests
        unit/foundation/JobSystemTests.cpp
        unit/foundation/JobResourceSchedulingTests.cpp
        unit/foundation/JobAdmissionTests.cpp
        unit/foundation/JobAdmissionTelemetryTests.cpp
        support/AllocationProbe.cpp
)

target_compile_features(HoroFoundationJobSystemTests PRIVATE cxx_std_20)
target_link_libraries(HoroFoundationJobSystemTests PRIVATE HoroEngine::Foundation)
# Explicit diagnostic target: run the same admission regressions through the joining fallback on a jthread-capable host.
# Excluded from ALL and CTest discovery so ordinary builds do not silently add another test/build stream.
add_executable(HoroJobAdmissionThreadFallbackTests EXCLUDE_FROM_ALL
        unit/foundation/JobAdmissionTests.cpp
        unit/foundation/JobAdmissionTelemetryTests.cpp
        support/AllocationProbe.cpp)
target_compile_features(HoroJobAdmissionThreadFallbackTests PRIVATE cxx_std_20)
target_compile_definitions(HoroJobAdmissionThreadFallbackTests PRIVATE HORO_JOB_TEST_FORCE_THREAD_FALLBACK=1)
target_link_libraries(HoroJobAdmissionThreadFallbackTests PRIVATE HoroEngine::Foundation Catch2::Catch2WithMain)
add_executable(HoroJobAdmissionPublicHeaderConsumer support/JobAdmissionPublicHeaderConsumer.cpp)
target_compile_features(HoroJobAdmissionPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroJobAdmissionPublicHeaderConsumer PRIVATE HoroEngine::Foundation)
add_test(NAME HoroJobAdmissionPublicHeaderConsumer COMMAND HoroJobAdmissionPublicHeaderConsumer)
set_tests_properties(HoroJobAdmissionPublicHeaderConsumer PROPERTIES LABELS "unit;foundation;jobs;headless;public_headers")
add_executable(HoroDirectoryCreationTests unit/foundation/DirectoryCreationTests.cpp)
target_compile_features(HoroDirectoryCreationTests PRIVATE cxx_std_20)
target_link_libraries(HoroDirectoryCreationTests PRIVATE HoroEngine::Platform)
target_include_directories(HoroDirectoryCreationTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
horo_register_catch_test(HoroDirectoryCreationTests LABELS "unit;platform;filesystem;headless")

add_executable(HoroImmutableFileStorageTests unit/platform/ImmutableFileStorageTests.cpp)
target_compile_features(HoroImmutableFileStorageTests PRIVATE cxx_std_20)
target_link_libraries(HoroImmutableFileStorageTests PRIVATE HoroEngine::PlatformImmutableFileStorage Threads::Threads)
target_include_directories(HoroImmutableFileStorageTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
horo_register_catch_test(HoroImmutableFileStorageTests LABELS "unit;platform;filesystem;headless;ci-windows;sonar-coverage")

target_sources(HoroPlatformDesktopPublicHeaderConsumer PRIVATE support/FileManagerPublicContract.cpp)
if(WIN32 OR (UNIX AND NOT ANDROID))
    add_library(HoroDynamicLibraryFixture MODULE fixtures/platform/DynamicLibraryFixture.c)
    target_compile_features(HoroDynamicLibraryFixture PRIVATE c_std_11)
    set_target_properties(HoroDynamicLibraryFixture PROPERTIES C_EXTENSIONS OFF)
    add_executable(HoroDynamicLibraryTests
        unit/platform/DynamicLibraryTests.cpp
        support/AllocationProbe.cpp)
    target_compile_features(HoroDynamicLibraryTests PRIVATE cxx_std_20)
    target_include_directories(HoroDynamicLibraryTests PRIVATE "${PROJECT_SOURCE_DIR}/tests/support")
    target_link_libraries(HoroDynamicLibraryTests PRIVATE HoroEngine::Platform Catch2::Catch2WithMain ${CMAKE_DL_LIBS})
    target_compile_definitions(HoroDynamicLibraryTests PRIVATE
        HORO_DYNAMIC_LIBRARY_FIXTURE_PATH="$<TARGET_FILE:HoroDynamicLibraryFixture>")
    add_dependencies(HoroDynamicLibraryTests HoroDynamicLibraryFixture)
    horo_register_catch_test(HoroDynamicLibraryTests
        LABELS "unit;platform;native;allocation;headless;ci-windows;sonar-coverage"
        PROPERTIES TIMEOUT 60)
endif()

add_executable(HoroFileManagerTests unit/platform/FileManagerTests.cpp)
target_compile_features(HoroFileManagerTests PRIVATE cxx_std_20)
target_link_libraries(HoroFileManagerTests PRIVATE HoroEngine::PlatformDesktop)
target_include_directories(HoroFileManagerTests PRIVATE "${PROJECT_SOURCE_DIR}/src/platform/desktop")
horo_register_catch_test(HoroFileManagerTests LABELS "unit;platform;filesystem;headless;ci-windows;sonar-coverage")
if (HORO_BUILD_EDITOR_GUI)
    # Opens a real desktop window only when explicitly built and invoked by a person.
    add_executable(HoroFileManagerSmoke EXCLUDE_FROM_ALL helpers/platform/FileManagerSmoke.cpp)
    target_link_libraries(HoroFileManagerSmoke PRIVATE HoroEngine::PlatformDesktop)
else ()
    target_compile_definitions(HoroFileManagerTests PRIVATE HORO_FILE_MANAGER_HEADLESS=1)
endif ()

add_executable(HoroPlatformTests
        support/AllocationProbe.cpp
        unit/platform/NativeCredentialBackendTests.cpp
        unit/platform/ExternalProcessByteChannelTests.cpp
        unit/platform/NativeProjectIoOwnersTests.cpp
        unit/foundation/PlatformTests.cpp
        unit/foundation/PlatformPublicationLockTests.cpp
        unit/foundation/PublicationReadTests.cpp
        unit/platform/NativePublicationFileSystemTests.cpp
)

add_executable(HoroProcessTestChild helpers/platform/ProcessTreeChild.cpp)
if(UNIX)
    target_sources(HoroPlatformTests PRIVATE unit/platform/ExternalProcessSignalPolicyTests.cpp)
endif()
target_compile_features(HoroProcessTestChild PRIVATE cxx_std_20)
target_link_libraries(HoroProcessTestChild PRIVATE HoroEngine::Platform)
add_dependencies(HoroPlatformTests HoroProcessTestChild)
target_compile_definitions(HoroPlatformTests PRIVATE HORO_PROCESS_TEST_CHILD="$<TARGET_FILE:HoroProcessTestChild>")

target_compile_features(HoroPlatformTests PRIVATE cxx_std_20)
target_link_libraries(HoroPlatformTests PRIVATE HoroEngine::Platform HoroEngine::PlatformProjectIo)
add_executable(HoroPlatformRequestTests
        support/AllocationProbe.cpp
        unit/platform_services/AchievementDefinitionRegistryTests.cpp
        unit/platform_services/PlatformCloudObjectsTests.cpp
        unit/platform_services/PlatformCloudTransferTests.cpp
        unit/platform_services/PlatformCloudProviderConformanceTests.cpp
        unit/platform_services/PlatformAchievementCoordinatorTests.cpp
        unit/platform_services/PlatformDefinitionRegistriesTests.cpp
        unit/platform_services/PlatformPresenceCoordinatorTests.cpp
        unit/platform_services/PlatformFriendsCoordinatorTests.cpp
        unit/platform_services/PlatformOfflineQueueStorageTests.cpp
        unit/platform_services/PlatformOfflineQueueStorageRevisionTests.cpp
        unit/platform_services/PlatformProgressionIdempotencyTests.cpp
        unit/platform_services/PlatformProgressionCoalescerTests.cpp
        unit/platform_services/PlatformProgressionReplayTests.cpp
        unit/application/ProgressionUseCasesTests.cpp
        unit/platform_services/PlatformOfflineQueueTests.cpp
        unit/platform_services/PlatformOfflineQueueLifecycleTests.cpp
        unit/platform_services/PlatformOfflineQueueCompactionTests.cpp
        unit/platform_services/PlatformProjectConfigurationTests.cpp
        unit/platform_services/PlatformProjectSettingsTests.cpp
        unit/platform_services/PlatformProviderManifestCookTests.cpp
        unit/platform_services/PlatformRequestTests.cpp
        unit/platform_services/PlatformCompletionQueueTests.cpp
        unit/platform_services/PlatformServiceErrorsTests.cpp
        unit/platform_services/PlatformServicesBackendTests.cpp
        unit/platform_services/PlatformServicesFrontendTests.cpp
        unit/platform_services/PlatformServicesMockBackend.cpp
        unit/platform_services/PlatformServicesMockBackendCore.cpp
        unit/platform_services/PlatformServicesMockBackendScheduling.cpp
        unit/platform_services/PlatformServicesMockBackendTests.cpp
        unit/platform_services/PlatformSessionObserverTests.cpp
        unit/platform_services/PlatformSessionBindingTests.cpp
        unit/platform_services/PlatformServicesMetricsTests.cpp
        unit/platform_services/PlatformStatCacheCoordinatorTests.cpp
        unit/platform_services/PlatformStableIdRegistryTests.cpp
        unit/platform_services/PlatformUserSessionTests.cpp
)
target_compile_features(HoroPlatformRequestTests PRIVATE cxx_std_20)
target_include_directories(HoroPlatformRequestTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroPlatformRequestTests PRIVATE HoroEngine::PlatformServices HoroEngine::ProgressionApplication Threads::Threads)
add_executable(HoroPlatformServicesAuthoringTests
        unit/application/PlatformServicesAuthoringTests.cpp
        unit/application/PlatformServicesPolicyCodecTests.cpp
        unit/application/PlatformServicesProjectSourcesTests.cpp
        unit/application/PlatformServicesProjectCookTests.cpp
)
target_compile_features(HoroPlatformServicesAuthoringTests PRIVATE cxx_std_20)
target_link_libraries(HoroPlatformServicesAuthoringTests PRIVATE HoroEngine::PlatformServicesAuthoring
        HoroEngine::ProjectSurfaceSettings HoroEngine::Security HoroEngine::Platform Catch2::Catch2WithMain nlohmann_json::nlohmann_json)
add_test(NAME HoroPlatformServicesAuthoringTests COMMAND HoroPlatformServicesAuthoringTests)
set_tests_properties(HoroPlatformServicesAuthoringTests PROPERTIES LABELS "unit;platform-services;project;headless")
target_sources(HoroPlatformServicesPublicHeaderConsumer PRIVATE support/PlatformStableIdReplacementPublicContract.cpp)
target_sources(HoroPlatformServicesAuthoringPublicHeaderConsumer PRIVATE support/PlatformServicesDefinitionCodecPublicContract.cpp)
target_sources(HoroApplicationPublicHeaderConsumer PRIVATE support/ProjectMigrationEntropyPublicContract.cpp)
target_sources(HoroEditorServicesPublicHeaderConsumer PRIVATE support/ProjectCreationPublicationPublicContract.cpp)
target_sources(HoroEditorServicesPublicHeaderConsumer PRIVATE support/ConfigurationSettingsPersistencePublicContract.cpp)
if(TARGET HoroGuiPublicHeaderConsumer)
    target_sources(HoroGuiPublicHeaderConsumer PRIVATE support/ProjectConfigurationModalPublicContract.cpp)
endif()


add_executable(HoroProgressionPublicConsumer support/ProgressionPublicHeaderConsumer.cpp)
target_compile_features(HoroProgressionPublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroProgressionPublicConsumer PRIVATE HoroEngine::ProgressionApplication)
add_test(NAME HoroProgressionPublicConsumer COMMAND HoroProgressionPublicConsumer)
set_tests_properties(HoroProgressionPublicConsumer PROPERTIES LABELS "unit;platform-services;headless")
# The reduced Windows preset builds this suite but runs only its opaque cloud contracts.
add_custom_target(HoroPlatformCloudProviderChecks DEPENDS HoroPlatformRequestTests)
if(WIN32)
    add_test(NAME HoroPlatformCloudProviderTests COMMAND HoroPlatformRequestTests "[cloud]")
    set_tests_properties(HoroPlatformCloudProviderTests PROPERTIES
            LABELS "unit;platform-services;cloud;headless;ci-windows" RUN_SERIAL TRUE TIMEOUT 90)
endif()
add_executable(HoroPlatformServicesCompositionTests unit/platform_services/PlatformServicesCompositionTests.cpp)
target_compile_features(HoroPlatformServicesCompositionTests PRIVATE cxx_std_20)
target_link_libraries(HoroPlatformServicesCompositionTests PRIVATE HoroEngine::PlatformServices Catch2::Catch2WithMain Threads::Threads)
add_test(NAME HoroPlatformServicesCompositionTests COMMAND HoroPlatformServicesCompositionTests)
add_executable(HoroPlatformFriendsPublicConsumer public_headers/PlatformFriendsConsumer.cpp)
target_compile_features(HoroPlatformFriendsPublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPlatformFriendsPublicConsumer PRIVATE HoroEngine::PlatformServices)
add_test(NAME HoroPlatformFriendsPublicConsumer COMMAND HoroPlatformFriendsPublicConsumer)
set_tests_properties(HoroPlatformFriendsPublicConsumer PROPERTIES LABELS "unit;platform-services;headless;public_headers")
set_tests_properties(HoroPlatformServicesCompositionTests PROPERTIES LABELS "unit;platform-services;headless;ci-windows")
add_executable(HoroGameplayTestServiceTests unit/application/GameplayTestServiceTests.cpp)
target_compile_features(HoroGameplayTestServiceTests PRIVATE cxx_std_20)
target_compile_definitions(HoroGameplayTestServiceTests PRIVATE
    HORO_GAMEPLAY_TEST_CTEST="${CMAKE_CTEST_COMMAND}"
    HORO_GAMEPLAY_TEST_CMAKE="${CMAKE_COMMAND}")
target_link_libraries(HoroGameplayTestServiceTests PRIVATE HoroEngine::GameplayBuild HoroEngine::Platform)
horo_register_catch_test(HoroGameplayTestServiceTests LABELS "unit;gameplay;headless")

add_executable(HoroGameplayBuildServiceTests
        unit/application/GameplayLibraryBuildTests.cpp
        unit/application/CompilerDiagnosticParserTests.cpp
        unit/application/GameplayBuildServiceTests.cpp
)
add_executable(HoroGameplayBuildOpaquePackageConsumer support/GameplayBuildPublicHeaderConsumer.cpp)
target_compile_features(HoroGameplayBuildOpaquePackageConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroGameplayBuildOpaquePackageConsumer PRIVATE HoroEngine::GameplayBuild)
add_test(NAME HoroGameplayBuildOpaquePackageConsumer COMMAND HoroGameplayBuildOpaquePackageConsumer)
set_tests_properties(HoroGameplayBuildOpaquePackageConsumer PROPERTIES LABELS "unit;gameplay;headless;sonar-coverage")
target_compile_features(HoroGameplayBuildServiceTests PRIVATE cxx_std_20)
target_compile_definitions(HoroGameplayBuildServiceTests PRIVATE
        HORO_GAMEPLAY_SDK_PACKAGE_DIR="${HORO_GAMEPLAY_SDK_PACKAGE_DIR}"
        HORO_GAMEPLAY_CMAKE_COMMAND="${CMAKE_COMMAND}"
    HORO_GAMEPLAY_CTEST_COMMAND="${CMAKE_CTEST_COMMAND}"
        HORO_GAMEPLAY_CXX_COMPILER="${CMAKE_CXX_COMPILER}"
        HORO_TEST_CMAKE_GENERATOR="${CMAKE_GENERATOR}"
)
target_link_libraries(HoroGameplayBuildServiceTests
        PRIVATE
        HoroEngine::GameplayBuild
        HoroEngine::PackageSecurity
        HoroEngine::GameplayModuleHost
        HoroEngine::Platform
        nlohmann_json::nlohmann_json miniz
)
add_executable(HoroEditorViewportSceneTests
        unit/editor/EditorViewportSceneTests.cpp
)

target_compile_features(HoroEditorViewportSceneTests PRIVATE cxx_std_20)
target_link_libraries(HoroEditorViewportSceneTests PRIVATE HoroEngine::EditorViewportScene)
if(TARGET HoroEditorVulkanGuiInternal)
    target_sources(HoroEditorViewportSceneTests PRIVATE unit/editor/EditorViewportVulkanCanvasProjectionTests.cpp)
    target_link_libraries(HoroEditorViewportSceneTests PRIVATE HoroEditorVulkanGuiInternal)
endif()
add_executable(HoroWorldBakeApplicationTests
        unit/application/WorldBakeReplicationTests.cpp
        unit/application/WorldBakeApplicationTests.cpp
        unit/application/WorldBakeNativeSourceTests.cpp
)
target_include_directories(HoroWorldBakeApplicationTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroWorldBakeApplicationTests PRIVATE
        HoroEngine::WorldBakeApplication HoroEngine::PlatformProjectReadFiles HoroEngine::Platform)
horo_register_catch_test(HoroWorldBakeApplicationTests LABELS "unit;headless;world_bake")

add_executable(HoroPartitionedWorldWorkspaceTests
        unit/editor/PartitionedWorldWorkspaceTests.cpp
        unit/editor/WorldSourceAuthoringTests.cpp
        unit/editor/PartitionedWorldResidencyTests.cpp
        unit/editor/PartitionedWorldObjectInspectionTests.cpp
        unit/editor/WorldLayerCommandsTests.cpp
        unit/editor/WorldCompositionBrowserTests.cpp
        unit/editor/PartitionedWorldSourceTests.cpp)
target_link_libraries(HoroPartitionedWorldWorkspaceTests PRIVATE HoroEngine::EditorModel)
target_include_directories(HoroPartitionedWorldWorkspaceTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
horo_register_catch_test(HoroPartitionedWorldWorkspaceTests LABELS "unit;headless;world_document")

add_executable(HoroSceneDocumentTests
        unit/editor/SceneAnimationHistoryTests.cpp
        unit/editor/NavigationSettingsSceneReloadTests.cpp
        unit/editor/SceneDocumentTests.cpp
        unit/editor/CharacterAuthoringTests.cpp
        unit/editor/NavigationPrefabInspectorTests.cpp
        unit/editor/NavigationInspectorTests.cpp
        unit/editor/PhysicsInspectorTests.cpp
        unit/editor/ColliderEditingTests.cpp
        unit/editor/SceneDocumentDuplicateIdentityTests.cpp
        unit/editor/SceneDocumentEditingTests.cpp
        unit/editor/AudioListenerAuthoringTests.cpp
        unit/editor/SceneDocumentExtractionTests.cpp
        unit/editor/EditorXrGeometryTests.cpp
        unit/editor/SceneDocumentPrefabTests.cpp
        unit/editor/SceneDocumentPrefabValueTests.cpp
        unit/editor/PrefabApplyTransactionTests.cpp
        unit/editor/PrefabHierarchyProjectionTests.cpp
        unit/editor/PrefabHierarchySourcesTests.cpp
        unit/editor/PrefabCreationTests.cpp
        unit/editor/PrefabCreationSchemaTests.cpp
        unit/editor/PrefabDocumentSessionTests.cpp
        unit/editor/PrefabSettingsDocumentTests.cpp
        unit/editor/PrefabDocumentSessionByteBoundaryTests.cpp
        unit/runtime/prefab/PrefabParserPersistenceFuzzTests.cpp
        unit/editor/PrefabAssetPreviewTests.cpp
)

add_library(HoroPrefabCreationPublicHeaderConsumer OBJECT support/PrefabCreationPublicContract.cpp)
target_compile_features(HoroPrefabCreationPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPrefabCreationPublicHeaderConsumer PRIVATE HoroEngine::EditorModel)
target_sources(HoroSceneDocumentTests PRIVATE $<TARGET_OBJECTS:HoroPrefabCreationPublicHeaderConsumer>)
target_compile_features(HoroSceneDocumentTests PRIVATE cxx_std_20)
target_link_libraries(HoroSceneDocumentTests PRIVATE HoroEngine::EditorRenderExtraction HoroEngine::SceneCook HoroEngine::EditorServices HoroPrefabHierarchyInternal)
target_include_directories(HoroSceneDocumentTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
add_test(NAME HoroPrefabParserFuzzPersistenceTests COMMAND HoroSceneDocumentTests "[prefab-fuzz][persistence]")
set_tests_properties(HoroPrefabParserFuzzPersistenceTests PROPERTIES
    LABELS "unit;prefab;fuzz;headless" TIMEOUT 60 RUN_SERIAL TRUE)
add_executable(HoroSceneDocumentPersistenceTests
        unit/editor/SceneDocumentPersistenceTests.cpp
        unit/editor/SceneDocumentRecoveryPathTests.cpp
        unit/editor/SceneDocumentAudioPersistenceTests.cpp
        unit/editor/SceneDocumentTriggerVolumePersistenceTests.cpp
        unit/editor/SceneDocumentGameplayPersistenceTests.cpp
        unit/editor/SceneDocumentComparisonPersistenceTests.cpp
        unit/editor/SceneDocumentFileWatchPersistenceTests.cpp
        unit/editor/SceneDocumentPersistenceTestSupport.cpp
)

target_compile_features(HoroSceneDocumentPersistenceTests PRIVATE cxx_std_20)
target_link_libraries(HoroSceneDocumentPersistenceTests PRIVATE HoroEngine::EditorServices)
add_executable(HoroSceneSourceTests
        unit/scene/PhysicsSurfaceSourceTests.cpp
        unit/scene/SceneSourceTests.cpp
        unit/scene/CharacterSceneSourceTests.cpp
        unit/scene/NavigationSceneSourceTests.cpp
)
target_compile_features(HoroSceneSourceTests PRIVATE cxx_std_20)
target_include_directories(HoroSceneSourceTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroSceneSourceTests PRIVATE HoroEngine::SceneSource Catch2::Catch2WithMain nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroSceneSourceTests LABELS "unit;scene;serialization;headless")
add_test(NAME HoroCharacterWirePropertyFuzzTests COMMAND HoroSceneSourceTests "[character-property]")
set_tests_properties(HoroCharacterWirePropertyFuzzTests PROPERTIES LABELS "unit;scene;character;property;fuzz;headless" TIMEOUT 90 RUN_SERIAL TRUE)
add_executable(HoroEditorViewportPickingTests
        unit/editor/EditorViewportPickingTests.cpp
)
target_compile_features(HoroEditorViewportPickingTests PRIVATE cxx_std_20)
target_link_libraries(HoroEditorViewportPickingTests PRIVATE HoroEngine::EditorRenderExtraction)
add_executable(HoroAssetSceneDropTests
        unit/editor/AssetSceneDropTests.cpp
)
target_compile_features(HoroAssetSceneDropTests PRIVATE cxx_std_20)
target_link_libraries(HoroAssetSceneDropTests PRIVATE HoroEngine::EditorRenderExtraction)
add_executable(HoroEditorViewportResourceTests
        unit/editor/EditorViewportResourcesTests.cpp
        unit/runtime/renderer/RenderFrontendTestSupport.cpp
)
if (TARGET HoroGui)
    target_compile_definitions(HoroEditorViewportResourceTests PRIVATE HORO_TEST_VIEWPORT_MCP=1)
    target_link_libraries(HoroEditorViewportResourceTests PRIVATE HoroEngine::Gui HoroEngine::AISceneIntegration
        HoroEngine::DecisionCookHost HoroMcpEditorCommandsInternal HoroEngine::McpController)
endif ()
if (TARGET HoroEditorViewportOpenGL)
    target_sources(HoroEditorViewportResourceTests PRIVATE unit/editor/OpenGLViewportImageCaptureTests.cpp)
    target_include_directories(HoroEditorViewportResourceTests PRIVATE "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(HoroEditorViewportResourceTests PRIVATE HoroEngine::EditorViewportOpenGL HoroThirdParty::Glad)
endif ()
target_link_libraries(HoroEditorViewportResourceTests
        PRIVATE
        HoroEngine::EditorViewportResources
        HoroEngine::RenderNull
        HoroRenderExternalImagesInterface
)

add_executable(HoroViewportOverlayTriangleTests unit/editor/ViewportOverlayTriangleTests.cpp)
target_link_libraries(HoroViewportOverlayTriangleTests PRIVATE HoroEngine::EditorViewportScene HoroEditorTestInternals)
horo_register_catch_test(HoroViewportOverlayTriangleTests LABELS "unit;editor;renderer;headless")

# White-box editor tests opt into implementation headers explicitly. Keep this
# non-installed test interface separate from every production usage requirement;
# legacy editor/... include spellings require the source root until those tests
# migrate to narrower per-subsystem spellings.
add_library(HoroEditorTestInternals INTERFACE)
target_include_directories(HoroEditorTestInternals INTERFACE ${PROJECT_SOURCE_DIR}/src)
set(HORO_EDITOR_WHITE_BOX_TEST_TARGETS
        HoroSourceEditorWidgetTests
        HoroCameraCutEditorIntegrationTests
        HoroEditorPlaySessionControllerTests
        HoroUpdateExperienceSessionTests
        HoroProjectGameplayRegistryTests
        HoroGuiScreenHostLifecycleTests
        HoroExtensionActivityViewTests
        HoroProjectCreationControllerTests
        HoroRendererAvailabilityTests
        HoroProjectMetadataTests
        HoroProjectOpenServiceTests
        HoroProjectMigrationIntegrationTests
        HoroEditorWorkspaceControllerTests
        HoroGameplayBehaviorFilenameModalStateTests
        HoroBuildReleaseModalSessionTests
        HoroEditorSelectionModelTests
        HoroEditorViewportModelTests
        HoroSourceSyntaxTests
        HoroHierarchyPanelRenderTests
        HoroHierarchyEditSessionTests
        HoroInspectorPanelRenderTests
        HoroInspectorEditSessionTests
        HoroGlobalDockPanelRenderTests
        HoroAssetBrowserInteractionSessionTests
        HoroViewportPanelRenderTests
        HoroTransformGizmoMathTests
        HoroEditorViewportSceneTests
        HoroSceneDocumentTests
        HoroSceneDocumentPersistenceTests
        HoroEditorViewportPickingTests
        HoroAssetSceneDropTests
        HoroEditorViewportResourceTests
)
foreach (target IN LISTS HORO_EDITOR_WHITE_BOX_TEST_TARGETS)
    if (TARGET ${target})
        target_link_libraries(${target} PRIVATE HoroEditorTestInternals)
    endif ()
endforeach ()

add_executable(HoroRenderBackendRegistryTests
        unit/runtime/renderer/RenderBackendRegistryTests.cpp
        unit/runtime/renderer/RenderCapabilitiesTests.cpp
)

target_compile_features(HoroRenderBackendRegistryTests PRIVATE cxx_std_20)
target_include_directories(HoroRenderBackendRegistryTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroRenderBackendRegistryTests
        PRIVATE
        HoroEngine::RenderNull
)
add_executable(HoroRenderGraphTests
        unit/runtime/renderer/PostProcessGraphTests.cpp
        unit/runtime/renderer/PostProcessVolumeTests.cpp
        unit/runtime/renderer/RenderGraphExecutionTests.cpp
        unit/runtime/renderer/UiPaintKernelTests.cpp
        unit/runtime/renderer/UiPaintFrameUploadTests.cpp
        unit/runtime/renderer/UiPaintGraphTests.cpp
        unit/runtime/renderer/RenderGraphSubmissionTests.cpp
        unit/runtime/renderer/RenderGraphTests.cpp
        unit/runtime/renderer/RenderGraphValidationTests.cpp
        unit/runtime/renderer/RenderGraphSynchronizationTests.cpp
        unit/runtime/renderer/RenderGraphTextureUploadTests.cpp
        unit/runtime/renderer/RenderGraphNativeReconstructionTests.cpp
)
target_compile_features(HoroRenderGraphTests PRIVATE cxx_std_20)
target_link_libraries(HoroRenderGraphTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroColorPipelineTests
        unit/runtime/renderer/ColorPipelineTests.cpp
        unit/runtime/renderer/ColorOutputProgramTests.cpp
        unit/runtime/renderer/ColorCreativeLookTests.cpp
        unit/runtime/renderer/SceneColorEncodingTests.cpp
        unit/runtime/renderer/ExposureTests.cpp
        unit/runtime/renderer/ExposureGpuKernelTests.cpp
)
target_compile_features(HoroColorPipelineTests PRIVATE cxx_std_20)
target_link_libraries(HoroColorPipelineTests PRIVATE HoroEngine::RenderApi Catch2::Catch2WithMain HoroColorOutputShaderRecipeInternal)
horo_register_catch_test(HoroColorPipelineTests LABELS "unit;renderer;color;exposure")
add_executable(HoroColorCreativeLookPackageTests
        unit/runtime/renderer/ColorCreativeLookPackageTests.cpp
        unit/runtime/renderer/ColorCreativeLookProducedPackageTests.cpp)
target_compile_features(HoroColorCreativeLookPackageTests PRIVATE cxx_std_20)
target_compile_definitions(HoroColorCreativeLookPackageTests PRIVATE
        HORO_CREATIVE_LOOK_FIXTURE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/renderer/color/creative-look-produced")
target_link_libraries(HoroColorCreativeLookPackageTests PRIVATE
        HoroColorOutputPackageInternal Catch2::Catch2WithMain nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroColorCreativeLookPackageTests LABELS "unit;renderer;color;look-package")
add_executable(HoroRegisterRasterMultiSampledReflectionTests
        unit/runtime/renderer/RegisterRasterMultiSampledReflectionTests.cpp)
target_compile_features(HoroRegisterRasterMultiSampledReflectionTests PRIVATE cxx_std_20)
target_compile_definitions(HoroRegisterRasterMultiSampledReflectionTests PRIVATE
    HORO_COLOR_OUTPUT_REFLECTION_FIXTURE_PATH="${PROJECT_SOURCE_DIR}/tests/fixtures/shaders/color_output_locked")
target_link_libraries(HoroRegisterRasterMultiSampledReflectionTests PRIVATE
    HoroShaderReflectionCookInternal HoroColorOutputShaderRecipeInternal)
horo_register_catch_test(HoroRegisterRasterMultiSampledReflectionTests LABELS "unit;renderer;color;shader;headless")
add_executable(HoroExposureGpuReflectionTests unit/runtime/renderer/ExposureGpuReflectionTests.cpp)
target_compile_features(HoroExposureGpuReflectionTests PRIVATE cxx_std_20)
target_compile_definitions(HoroExposureGpuReflectionTests PRIVATE
    HORO_EXPOSURE_GPU_REFLECTION_FIXTURE_PATH="${PROJECT_SOURCE_DIR}/tests/fixtures/shaders/exposure_gpu_locked")
target_link_libraries(HoroExposureGpuReflectionTests PRIVATE HoroShaderReflectionCookInternal)
horo_register_catch_test(HoroExposureGpuReflectionTests LABELS "unit;renderer;shader;exposure")
target_sources(HoroRenderApiPublicHeaderConsumer PRIVATE support/ColorPipelinePublicHeaderConsumer.cpp)
add_executable(HoroRenderGraphInspectionTests unit/runtime/renderer/RenderGraphInspectionTests.cpp)
target_compile_features(HoroRenderGraphInspectionTests PRIVATE cxx_std_20)
target_link_libraries(HoroRenderGraphInspectionTests PRIVATE HoroEngine::RenderApi nlohmann_json::nlohmann_json)
add_executable(HoroRenderGraphLifetimeTests
        unit/runtime/renderer/RenderGraphLifetimeTests.cpp
)
target_compile_features(HoroRenderGraphLifetimeTests PRIVATE cxx_std_20)
target_link_libraries(HoroRenderGraphLifetimeTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroTemporalHistoryTests
        unit/runtime/renderer/TemporalHistoryTests.cpp
)
target_compile_features(HoroTemporalHistoryTests PRIVATE cxx_std_20)
target_link_libraries(HoroTemporalHistoryTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroMotionHistoryTests
        unit/runtime/renderer/MotionHistoryTests.cpp
)
target_compile_features(HoroMotionHistoryTests PRIVATE cxx_std_20)
target_include_directories(HoroMotionHistoryTests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(HoroMotionHistoryTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroRenderSubmissionTests
        unit/runtime/renderer/RenderSubmissionTests.cpp
)
target_compile_features(HoroRenderSubmissionTests PRIVATE cxx_std_20)
target_link_libraries(HoroRenderSubmissionTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroRenderAdapterTests
        unit/runtime/renderer/RenderAdapterTests.cpp
)
target_compile_features(HoroRenderAdapterTests PRIVATE cxx_std_20)
target_link_libraries(HoroRenderAdapterTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroRenderDisplayTests
        unit/runtime/renderer/RenderDisplayTests.cpp
        unit/runtime/renderer/RenderPresentationOutputTests.cpp
)
target_compile_features(HoroRenderDisplayTests PRIVATE cxx_std_20)
target_link_libraries(HoroRenderDisplayTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroFramePacingTests
        unit/runtime/renderer/FramePacingTests.cpp
        unit/runtime/renderer/DynamicResolutionTests.cpp
)
target_compile_features(HoroFramePacingTests PRIVATE cxx_std_20)
target_link_libraries(HoroFramePacingTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroPresentModeTests
        unit/runtime/renderer/PresentModeTests.cpp
)
target_compile_features(HoroPresentModeTests PRIVATE cxx_std_20)
target_link_libraries(HoroPresentModeTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroRenderSurfaceLifecycleTests
        unit/runtime/renderer/RenderSurfaceLifecycleTests.cpp
)
target_compile_features(HoroRenderSurfaceLifecycleTests PRIVATE cxx_std_20)
target_link_libraries(HoroRenderSurfaceLifecycleTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroEditorPresentationSurfaceTests unit/editor/EditorPresentationSurfaceTests.cpp)
target_compile_features(HoroEditorPresentationSurfaceTests PRIVATE cxx_std_20)
target_link_libraries(HoroEditorPresentationSurfaceTests PRIVATE HoroEditorPresentationSurfaceInternal)
add_executable(HoroRenderResourceDescriptorTests
        unit/runtime/renderer/RenderResourceDescriptorTests.cpp
)
target_compile_features(HoroRenderResourceDescriptorTests PRIVATE cxx_std_20)
target_link_libraries(HoroRenderResourceDescriptorTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroShaderManifestTests
        unit/runtime/renderer/ShaderManifestTests.cpp
)
target_compile_features(HoroShaderManifestTests PRIVATE cxx_std_20)
target_include_directories(HoroShaderManifestTests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(HoroShaderManifestTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroShaderPermutationTests
        unit/runtime/renderer/ShaderPermutationTests.cpp
)
target_compile_features(HoroShaderPermutationTests PRIVATE cxx_std_20)
target_include_directories(HoroShaderPermutationTests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(HoroShaderPermutationTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroPipelinePreparationTests
        unit/runtime/renderer/PipelinePreparationTests.cpp
)
target_compile_features(HoroPipelinePreparationTests PRIVATE cxx_std_20)
target_include_directories(HoroPipelinePreparationTests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(HoroPipelinePreparationTests PRIVATE HoroEngine::RenderApi)

add_executable(HoroPipelineCacheTests
        unit/runtime/renderer/PipelineCacheTests.cpp
        unit/runtime/renderer/RenderShaderResourceDescriptorTests.cpp
)
target_compile_features(HoroPipelineCacheTests PRIVATE cxx_std_20)
target_include_directories(HoroPipelineCacheTests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(HoroPipelineCacheTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroShaderReflectionTests
        unit/runtime/renderer/ShaderReflectionTests.cpp
)
target_compile_features(HoroShaderReflectionTests PRIVATE cxx_std_20)
target_include_directories(HoroShaderReflectionTests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(HoroShaderReflectionTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroMaterialBindingTests
        unit/runtime/renderer/MaterialBindingTests.cpp
        unit/runtime/renderer/MaterialParameterPackingTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroMaterialBindingTests PRIVATE cxx_std_20)
target_include_directories(HoroMaterialBindingTests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(HoroMaterialBindingTests PRIVATE HoroEngine::RenderApi Threads::Threads)
add_executable(HoroMaterialBindingPublicHeaderConsumer support/MaterialBindingPublicHeaderConsumer.cpp)
target_compile_features(HoroMaterialBindingPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroMaterialBindingPublicHeaderConsumer PRIVATE HoroEngine::RenderApi)
add_test(NAME HoroMaterialBindingPublicHeaderConsumer COMMAND HoroMaterialBindingPublicHeaderConsumer)
set_tests_properties(HoroMaterialBindingPublicHeaderConsumer PROPERTIES LABELS "unit;renderer;headless;ci-windows")

add_executable(HoroStandardPbrMaterialTests
        unit/runtime/renderer/StandardPbrMaterialTests.cpp
)
add_executable(HoroMultiviewSceneExtractionTests
        unit/runtime/renderer/MultiviewSceneExtractionTests.cpp
        unit/runtime/renderer/MultiviewShaderParameterTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroMultiviewSceneExtractionTests PRIVATE cxx_std_20)
target_include_directories(HoroMultiviewSceneExtractionTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroMultiviewSceneExtractionTests PRIVATE HoroEngine::RenderApi)
horo_register_catch_test(HoroMultiviewSceneExtractionTests LABELS "unit;renderer;xr;headless")
add_executable(HoroMultiviewSceneExtractionPublicHeaderConsumer public_headers/MultiviewSceneExtractionConsumer.cpp)
target_compile_features(HoroMultiviewSceneExtractionPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroMultiviewSceneExtractionPublicHeaderConsumer PRIVATE HoroEngine::RenderApi)
add_test(NAME HoroMultiviewSceneExtractionPublicHeaderConsumer COMMAND HoroMultiviewSceneExtractionPublicHeaderConsumer)
set_tests_properties(HoroMultiviewSceneExtractionPublicHeaderConsumer PROPERTIES LABELS "unit;renderer;xr;headless;ci-windows")
target_compile_features(HoroStandardPbrMaterialTests PRIVATE cxx_std_20)
target_include_directories(HoroStandardPbrMaterialTests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(HoroStandardPbrMaterialTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroGpuParticleLayoutTests unit/runtime/renderer/GpuParticleLayoutTests.cpp)
target_compile_features(HoroGpuParticleLayoutTests PRIVATE cxx_std_20)
target_link_libraries(HoroGpuParticleLayoutTests PRIVATE HoroEngine::RenderApi)
horo_register_catch_test(HoroGpuParticleLayoutTests LABELS "unit;renderer;vfx;headless")

add_executable(HoroVfxGpuGraphTests unit/runtime/renderer/VfxGpuGraphWorkloadTests.cpp)
target_compile_features(HoroVfxGpuGraphTests PRIVATE cxx_std_20)
target_link_libraries(HoroVfxGpuGraphTests PRIVATE HoroEngine::RenderApi)
horo_register_catch_test(HoroVfxGpuGraphTests LABELS "unit;renderer;vfx;headless")

add_executable(HoroRenderOriginSceneTests
    support/AllocationProbe.cpp
    unit/runtime/renderer/RenderOriginSceneTests.cpp)
target_compile_features(HoroRenderOriginSceneTests PRIVATE cxx_std_20)
target_include_directories(HoroRenderOriginSceneTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroRenderOriginSceneTests PRIVATE
    HoroEngine::RenderFrontend HoroEngine::RenderNull HoroEngine::SceneRenderExtraction)
horo_register_catch_test(HoroRenderOriginSceneTests LABELS "unit;renderer;headless")

add_executable(HoroLightCullingTests
        unit/runtime/renderer/LightCullingGraphTests.cpp
        unit/runtime/renderer/LightCullingTests.cpp
        unit/runtime/renderer/ClusteredLightGridTests.cpp
        unit/runtime/renderer/ClusteredLightPreparationTests.cpp
        unit/runtime/renderer/LightFrameUploadTests.cpp
        unit/runtime/renderer/LightCullingKernelTests.cpp
        unit/runtime/renderer/LightSceneExtractionTests.cpp
)
target_compile_features(HoroLightCullingTests PRIVATE cxx_std_20)
target_link_libraries(HoroLightCullingTests PRIVATE HoroEngine::SceneRenderExtraction)
add_executable(HoroLightFramePoolTests unit/runtime/renderer/LightFrameBufferPoolTests.cpp)
target_compile_features(HoroLightFramePoolTests PRIVATE cxx_std_20)
target_link_libraries(HoroLightFramePoolTests PRIVATE HoroEngine::RenderFrontend HoroEngine::RenderNull)

add_executable(HoroStandardPbrPassPlanTests
        unit/runtime/renderer/StandardPbrPassPlanTests.cpp
)
target_compile_features(HoroStandardPbrPassPlanTests PRIVATE cxx_std_20)
target_include_directories(HoroStandardPbrPassPlanTests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(HoroStandardPbrPassPlanTests PRIVATE HoroEngine::RenderApi)
add_executable(HoroShaderCompilerPipelineTests
        unit/runtime/renderer/ShaderArtifactTests.cpp
        unit/runtime/renderer/ShaderCompilerPipelineTests.cpp
        unit/runtime/renderer/ShaderCompilerToolchainTests.cpp
        unit/runtime/renderer/RegisterRasterToolchainTests.cpp
        unit/runtime/renderer/ViewportShaderCompilerIntegrationTests.cpp
        unit/application/ShaderBuildServiceTests.cpp
)
target_compile_features(HoroShaderCompilerPipelineTests PRIVATE cxx_std_20)
target_include_directories(HoroShaderCompilerPipelineTests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(HoroShaderCompilerPipelineTests PRIVATE HoroEngine::ShaderCompilerToolchain HoroEngine::ShaderBuild
    HoroEngine::Platform HoroEditorViewportShaderRecipeInternal HoroEditorNativeReconstructionReleaseCookInternal
    HoroEditorNativeReconstructionReleaseLayoutInternal HoroEditorVulkanShaderInternal HoroColorOutputCookInternal
    HoroColorOutputShaderRecipeInternal)
add_executable(HoroShaderReflectionCookTests unit/runtime/renderer/ShaderReflectionCookTests.cpp
    unit/runtime/renderer/RegisterRasterStorageNormalizationTests.cpp
    unit/runtime/renderer/LightCullingMetalReflectionTests.cpp
    unit/runtime/renderer/RegisterRasterReflectionCookTests.cpp
    unit/runtime/renderer/RegisterRasterNormalizationTests.cpp
    unit/runtime/renderer/UiPaintReflectionCookTests.cpp
    unit/runtime/renderer/VfxReflectionCookTests.cpp
    support/LockedVfxShaderFixture.cpp)
target_compile_features(HoroShaderReflectionCookTests PRIVATE cxx_std_20)
target_compile_definitions(HoroShaderReflectionCookTests PRIVATE
        HORO_VFX_LOCKED_FIXTURE_DIRECTORY="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/shaders/vfx_locked")
target_include_directories(HoroShaderReflectionCookTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_link_libraries(HoroShaderReflectionCookTests PRIVATE HoroEditorVulkanShaderInternal)
horo_register_catch_test(HoroShaderReflectionCookTests LABELS "unit;renderer;shader;headless")

add_executable(HoroRenderFrontendTests
        support/AllocationProbe.cpp
        unit/runtime/renderer/RenderParallelWorkTests.cpp
        unit/runtime/renderer/RenderFrameInputTests.cpp
        unit/runtime/renderer/RenderGraphResourceLeaseTests.cpp
        unit/runtime/renderer/RenderGraphTemplateTests.cpp
        unit/runtime/renderer/RenderGraphTransientResourceTests.cpp
        unit/runtime/renderer/RenderGraphTransientReservationTests.cpp
        unit/runtime/renderer/RenderFrontendTests.cpp
        unit/runtime/renderer/ImageProviderRegistryTests.cpp
        unit/runtime/renderer/RenderFrontendLightPreparationTests.cpp
        unit/runtime/renderer/RenderGraphMaterialRasterTests.cpp
        unit/runtime/renderer/RenderGraphMaterialRetentionBoundaryTests.cpp
        unit/runtime/renderer/RenderSubmissionAllocatorTests.cpp
        unit/runtime/renderer/RenderFrontendTestSupport.cpp
        unit/runtime/renderer/RenderFrontendAdmissionTests.cpp
        unit/runtime/renderer/RenderFrontendColorTextureAdmissionTests.cpp
        unit/runtime/renderer/RenderMultiviewContentsTests.cpp
        unit/runtime/renderer/RenderFrontendLifecycleTests.cpp
            unit/runtime/renderer/RenderFrontendGuiCompositionTests.cpp
        unit/runtime/renderer/RenderFrontendPresentationTests.cpp
        unit/runtime/renderer/RenderFrontendRecoveryTests.cpp
        unit/runtime/renderer/RenderFrontendReconstructionSubmissionTests.cpp
        unit/runtime/renderer/RenderFrontendTerrainGraphTests.cpp
        unit/runtime/renderer/RenderFrontendReservationTests.cpp
        unit/runtime/renderer/RenderMemoryCostQueryContractTests.cpp
        unit/runtime/renderer/RenderFrontendInspectionTests.cpp
        unit/runtime/renderer/RenderReadbackTests.cpp
        unit/runtime/renderer/RenderTransferTests.cpp
        unit/runtime/renderer/RenderResourceRegistryTests.cpp
        unit/runtime/renderer/VfxGpuInventoryLeaseTests.cpp
        unit/runtime/renderer/VfxGpuFrontendTests.cpp
        unit/runtime/renderer/VfxGpuProtocolProvider.h
        unit/runtime/renderer/RenderResourceRegistryRollbackTests.cpp
        unit/runtime/renderer/RenderNativeRetirementTests.cpp
        unit/runtime/renderer/RenderFrontendClosingTests.cpp
        unit/runtime/renderer/UiRenderCompositionTests.cpp
        unit/runtime/renderer/UiRenderSubmissionTests.cpp
        unit/runtime/renderer/UiPaintLeaseTests.cpp
        unit/runtime/renderer/UiPaintFrameBufferPoolTests.cpp
        unit/runtime/renderer/UiPaintCanvasSurfaceTests.cpp
        unit/runtime/renderer/UiPaintProgramTests.cpp
        unit/runtime/renderer/UiPaintProgramLifetimeTests.cpp
        unit/runtime/renderer/UiPaintProgramBindingTests.cpp
)

target_compile_features(HoroRenderFrontendTests PRIVATE cxx_std_20)
target_include_directories(HoroRenderFrontendTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/runtime/renderer/frontend
        ${PROJECT_SOURCE_DIR}/tests
)
target_link_libraries(HoroRenderFrontendTests
        PRIVATE
        HoroRenderGraphContentsInternal
        HoroEngine::TerrainRenderIntegration
        HoroRenderGraphTemplateInterface
        HoroRenderExternalImagesInterface
        HoroEngine::RenderFrontend
        HoroEngine::RenderNull
        HoroEngine::VfxApi
)
add_executable(HoroRenderMemoryBudgetTests
        support/AllocationProbe.cpp
        unit/runtime/renderer/RenderMemoryBudgetTests.cpp
)
target_compile_features(HoroRenderMemoryBudgetTests PRIVATE cxx_std_20)
target_include_directories(HoroRenderMemoryBudgetTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRenderMemoryBudgetTests PRIVATE HoroEngine::RenderFrontend)
add_executable(HoroRuntimeLifecycleTests
        support/AllocationProbe.cpp
        unit/runtime/lifecycle/RuntimeDispatchEvidenceTests.cpp
        unit/runtime/lifecycle/RuntimeFixedCommitTests.cpp
        unit/runtime/lifecycle/RuntimeLifecycleTests.cpp
        unit/runtime/lifecycle/RuntimeLifecycleTestFixture.h
        unit/runtime/lifecycle/UiAnimationCommittedTicksTests.cpp
        unit/runtime/lifecycle/UiPresentationEvidenceTests.cpp
        unit/runtime/lifecycle/RuntimeSimulationTimingTests.cpp
)
target_compile_features(HoroRuntimeLifecycleTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeLifecycleTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroRuntimeLifecycleTests
        PRIVATE
        HoroRuntimeFrameInternal
        HoroUiAnimationIntegrationInternal
        HoroEngine::Runtime
        HoroEngine::Platform
        HoroEngine::RenderFrontend
        HoroEngine::RenderNull
)
add_executable(HoroAndroidLifecycleTests
        unit/platform/AndroidLifecycleTests.cpp
)
target_compile_features(HoroAndroidLifecycleTests PRIVATE cxx_std_20)
target_include_directories(HoroAndroidLifecycleTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/platform/android
)
target_link_libraries(HoroAndroidLifecycleTests PRIVATE HoroEngine::Platform)
add_executable(HoroAndroidStorageTests unit/platform/AndroidStorageTests.cpp)
target_compile_features(HoroAndroidStorageTests PRIVATE cxx_std_20)
target_include_directories(HoroAndroidStorageTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/platform/android
        ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroAndroidStorageTests PRIVATE HoroEngine::Platform)
add_executable(HoroRuntimeSaveIdentityTests
        support/AllocationProbe.cpp
        unit/runtime/save/SaveIdentityTests.cpp
)
target_compile_features(HoroRuntimeSaveIdentityTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveIdentityTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveTelemetryTests unit/runtime/save/SaveTelemetryTests.cpp support/AllocationProbe.cpp)
target_include_directories(HoroRuntimeSaveTelemetryTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(HoroRuntimeSaveTelemetryTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveTelemetryTests PRIVATE HoroEngine::Runtime HoroEngine::Application HoroEngine::PlatformServices Threads::Threads)
if (Python3_Interpreter_FOUND AND NOT CMAKE_CROSSCOMPILING)
    add_test(NAME HoroRuntimeSaveTelemetryTests::InterruptedHostBundle
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/python/save_observability_interruption_fixture.py"
            "$<TARGET_FILE:HoroRuntimeSaveTelemetryTests>" "$<TARGET_FILE_DIR:HoroRuntimeSaveTelemetryTests>")
    set_tests_properties(HoroRuntimeSaveTelemetryTests::InterruptedHostBundle PROPERTIES
        LABELS "unit;save;telemetry;ci-windows" TIMEOUT 60)
endif ()
add_executable(HoroRuntimeSaveDiagnosticsTests
        unit/runtime/save/SaveDiagnosticsTests.cpp
)
target_compile_features(HoroRuntimeSaveDiagnosticsTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveDiagnosticsTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveRootResolverTests
        unit/runtime/save/SaveRootResolverTests.cpp
)
target_compile_features(HoroRuntimeSaveRootResolverTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveRootResolverTests PRIVATE HoroEngine::Runtime HoroEngine::Platform)

add_executable(HoroRuntimeSaveStorageQualificationTests
        unit/runtime/save/SaveStorageQualificationTests.cpp
        unit/runtime/save/SaveStorageRecoveryQualificationTests.cpp
        unit/runtime/save/SaveStorageLifecycleQualificationTests.cpp)
target_compile_features(HoroRuntimeSaveStorageQualificationTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveStorageQualificationTests PRIVATE HoroEngine::Runtime)
horo_register_catch_test(HoroRuntimeSaveStorageQualificationTests LABELS "unit;save;qualification;headless;ci-windows")

add_executable(HoroSaveStorageUserStateQualificationTests unit/application/SaveStorageUserStateQualificationTests.cpp)
target_compile_features(HoroSaveStorageUserStateQualificationTests PRIVATE cxx_std_20)
target_include_directories(HoroSaveStorageUserStateQualificationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/save)
target_link_libraries(HoroSaveStorageUserStateQualificationTests PRIVATE HoroEngine::Runtime HoroEngine::UserStateMigration)
horo_register_catch_test(HoroSaveStorageUserStateQualificationTests LABELS "unit;save;qualification;release;headless;ci-windows")

add_executable(HoroRuntimeSaveFilesystemLockTests
        unit/runtime/save/SaveFilesystemLockTests.cpp
)
target_compile_features(HoroRuntimeSaveFilesystemLockTests PRIVATE cxx_std_20)
# Deliberate non-installed test boundary: only the immutable native read mechanism is staged.
add_library(HoroSaveFilesystemReadInternal INTERFACE)
set(save_read_internal_root "${CMAKE_CURRENT_BINARY_DIR}/save-read-internal")
foreach(header SaveFilesystemPinnedRead.h SaveFilesystemStoragePlatform.h SaveFilesystemStorageDetails.h)
    configure_file("${PROJECT_SOURCE_DIR}/src/runtime/save/${header}" "${save_read_internal_root}/${header}" COPYONLY)
endforeach()
target_include_directories(HoroSaveFilesystemReadInternal INTERFACE "${save_read_internal_root}")
target_link_libraries(HoroSaveFilesystemReadInternal INTERFACE HoroEngine::Runtime)
target_link_libraries(HoroRuntimeSaveFilesystemLockTests PRIVATE HoroSaveFilesystemReadInternal HoroEngine::Platform)

add_executable(HoroRuntimeSaveNamespaceTests
        unit/runtime/save/SaveNamespaceTests.cpp
)
target_compile_features(HoroRuntimeSaveNamespaceTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveNamespaceTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveParticipantRegistryTests
        support/AllocationProbe.cpp
        unit/runtime/save/SaveParticipantRegistryTests.cpp
)
target_compile_features(HoroRuntimeSaveParticipantRegistryTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeSaveParticipantRegistryTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroRuntimeSaveParticipantRegistryTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveSessionPublicConsumer support/RuntimeSaveSessionPublicConsumer.cpp)
target_compile_features(HoroRuntimeSaveSessionPublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveSessionPublicConsumer PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveSessionTests unit/runtime/save/RuntimeSaveSessionTests.cpp
        unit/runtime/save/RuntimeSaveSessionCapturePreparationTests.cpp)
target_compile_features(HoroRuntimeSaveSessionTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveSessionTests PRIVATE HoroEngine::Runtime)
horo_register_catch_test(HoroRuntimeSaveSessionTests LABELS "unit;runtime;save")
add_executable(HoroRuntimeSaveCaptureSnapshotTests
        support/AllocationProbe.cpp
        unit/runtime/save/SaveCaptureSnapshotTests.cpp
        unit/runtime/save/SaveCaptureSnapshotEdgeTests.cpp
        unit/runtime/save/SaveGameplayPersistenceTests.cpp
        unit/runtime/save/SaveGameplayPersistenceLifetimeTests.cpp
)
target_compile_features(HoroRuntimeSaveCaptureSnapshotTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeSaveCaptureSnapshotTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroRuntimeSaveCaptureSnapshotTests PRIVATE HoroEngine::Runtime HoroEngine::GameplayRuntime)
add_executable(HoroRuntimeSaveRestoreTransactionTests
        support/AllocationProbe.cpp
        unit/runtime/save/SaveRestoreTransactionTests.cpp
        unit/runtime/save/SaveGameplayCheckpointTests.cpp
)
target_compile_features(HoroRuntimeSaveRestoreTransactionTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeSaveRestoreTransactionTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroRuntimeSaveRestoreTransactionTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeUiIdentityTests
        unit/runtime/ui/UiIdentityTests.cpp
)
target_compile_features(HoroRuntimeUiIdentityTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiIdentityTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiImageResourceTests
        unit/runtime/ui/UiImageResourceTests.cpp
)
target_compile_features(HoroRuntimeUiImageResourceTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiImageResourceTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiBindingTests
        unit/runtime/ui/UiBindingTests.cpp
)
target_compile_features(HoroRuntimeUiBindingTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiBindingTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiBindingStoreTests unit/runtime/ui/UiBindingStoreTests.cpp)
add_executable(HoroRuntimeUiBindingWriteTests
        unit/runtime/ui/UiBindingWriteTests.cpp
        unit/runtime/ui/UiBindingWriteConflictTests.cpp
        unit/runtime/ui/UiBindingWriteLifecycleTests.cpp
        unit/runtime/ui/UiBindingWritePublicationTests.cpp
        unit/runtime/ui/UiBindingWriteTestFixture.cpp
        unit/runtime/ui/UiBindingWriteTestAuthority.cpp
        unit/runtime/ui/UiBindingWriteTestAllocations.cpp
)
target_compile_features(HoroRuntimeUiBindingWriteTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiBindingWriteTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiBindingWritePublicHeaderConsumer support/RuntimeUiBindingWritePublicHeaderConsumer.cpp)
target_compile_features(HoroRuntimeUiBindingWritePublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiBindingWritePublicHeaderConsumer PRIVATE HoroEngine::RuntimeUi)
add_test(NAME HoroRuntimeUiBindingWritePublicHeaderConsumer COMMAND HoroRuntimeUiBindingWritePublicHeaderConsumer)
set_tests_properties(HoroRuntimeUiBindingWritePublicHeaderConsumer PROPERTIES LABELS "unit;runtime_ui;headless")
target_compile_features(HoroRuntimeUiBindingStoreTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiBindingStoreTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiScreenTransitionTests
        unit/runtime/ui/UiScreenTransitionTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiScreenTransitionTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiScreenTransitionTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiScreenTransitionTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiScreenTransitionPublicHeaderConsumer support/RuntimeUiScreenTransitionPublicHeaderConsumer.cpp)
target_compile_features(HoroRuntimeUiScreenTransitionPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiScreenTransitionPublicHeaderConsumer PRIVATE HoroEngine::RuntimeUi)
add_test(NAME HoroRuntimeUiScreenTransitionPublicHeaderConsumer COMMAND HoroRuntimeUiScreenTransitionPublicHeaderConsumer)
set_tests_properties(HoroRuntimeUiScreenTransitionPublicHeaderConsumer PROPERTIES LABELS "unit;runtime_ui;headless")
add_executable(HoroRuntimeUiCapabilityTests
        unit/runtime/ui/RuntimeUiCapabilityTests.cpp
        integration/gameplay/GameplayRuntimeUiHostTests.cpp
        integration/gameplay/LuaRuntimeUiTransportTests.cpp
        integration/gameplay/LuaRuntimeUiLifecycleTests.cpp
        unit/runtime/ui/UiHotReloadTestFixture.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiCapabilityTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiCapabilityTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/helpers"
        "${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/ui")
target_compile_definitions(HoroRuntimeUiCapabilityTests PRIVATE
        HORO_TEST_SOURCE_ROOT="${PROJECT_SOURCE_DIR}"
        HORO_TEST_GAME_MODULE_PATH="$<TARGET_FILE:HoroTestGameModule>"
        HORO_TEST_GAME_MODULE_REVISION_PATH="${HORO_TEST_GAME_MODULE_REVISION_FILE}")
target_link_libraries(HoroRuntimeUiCapabilityTests PRIVATE HoroEngine::RuntimeUi HoroEngine::GameplayModuleHost
        HoroEngine::Platform HoroEngine::GameplayLua HoroRuntimeUiLuaTestingInternal HoroNetworkProductHost HoroEngine::GameplayAiIntegration)
add_dependencies(HoroRuntimeUiCapabilityTests HoroTestGameModule)
target_sources(HoroRuntimeUiPublicHeaderConsumer PRIVATE support/RuntimeUiCapabilityPublicContract.cpp)
target_sources(HoroGameplayModuleHostPublicHeaderConsumer PRIVATE support/GameplayRuntimeUiHostPublicContract.cpp)
add_executable(HoroRuntimeUiHotReloadTests
        unit/runtime/ui/UiHotReloadTests.cpp
        unit/runtime/ui/UiHotReloadTestFixture.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiHotReloadTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiHotReloadTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiHotReloadTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiSceneReconciliationTests
        unit/runtime/ui/UiSceneReconciliationTests.cpp
        unit/runtime/ui/UiHotReloadTestFixture.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiSceneReconciliationTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiSceneReconciliationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiSceneReconciliationTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiSceneReconciliationPublicHeaderConsumer support/RuntimeUiSceneReconciliationPublicHeaderConsumer.cpp)
target_compile_features(HoroRuntimeUiSceneReconciliationPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiSceneReconciliationPublicHeaderConsumer PRIVATE HoroEngine::RuntimeUi)
add_test(NAME HoroRuntimeUiSceneReconciliationPublicHeaderConsumer COMMAND HoroRuntimeUiSceneReconciliationPublicHeaderConsumer)
set_tests_properties(HoroRuntimeUiSceneReconciliationPublicHeaderConsumer PROPERTIES LABELS "unit;runtime_ui;headless")
add_executable(HoroSceneIdentityContractConsumer support/SceneIdentityContractConsumer.cpp)
target_compile_features(HoroSceneIdentityContractConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroSceneIdentityContractConsumer PRIVATE HoroEngine::SceneIdentity)
add_test(NAME HoroSceneIdentityContractConsumer COMMAND HoroSceneIdentityContractConsumer)
set_tests_properties(HoroSceneIdentityContractConsumer PROPERTIES LABELS "unit;runtime;headless")
add_executable(HoroRuntimeUiOverlayLifecycleTests
        unit/runtime/ui/UiOverlayLifecycleTests.cpp
        unit/runtime/ui/UiHotReloadTestFixture.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiOverlayLifecycleTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiOverlayLifecycleTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiOverlayLifecycleTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiHudAssociationTests
        unit/runtime/ui/UiHudAssociationTests.cpp
        unit/runtime/ui/UiHotReloadTestFixture.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiHudAssociationTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiHudAssociationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiHudAssociationTests PRIVATE HoroEngine::RuntimeUi HoroEngine::CinematicRuntime)
add_executable(HoroRuntimeUiHudPublicHeaderConsumer support/RuntimeUiHudPublicHeaderConsumer.cpp)
target_compile_features(HoroRuntimeUiHudPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiHudPublicHeaderConsumer PRIVATE HoroEngine::RuntimeUi)
add_test(NAME HoroRuntimeUiHudPublicHeaderConsumer COMMAND HoroRuntimeUiHudPublicHeaderConsumer)
set_tests_properties(HoroRuntimeUiHudPublicHeaderConsumer PROPERTIES LABELS "unit;runtime_ui;headless;public_headers")
target_sources(HoroRuntimeUiPublicHeaderConsumer PRIVATE support/RuntimeUiOverlayPublicContract.cpp)
add_executable(HoroRuntimeUiHotReloadPublicHeaderConsumer support/RuntimeUiHotReloadPublicHeaderConsumer.cpp)
target_compile_features(HoroRuntimeUiHotReloadPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiHotReloadPublicHeaderConsumer PRIVATE HoroEngine::RuntimeUi)
add_test(NAME HoroRuntimeUiHotReloadPublicHeaderConsumer COMMAND HoroRuntimeUiHotReloadPublicHeaderConsumer)
set_tests_properties(HoroRuntimeUiHotReloadPublicHeaderConsumer PROPERTIES LABELS "unit;runtime_ui;headless")
add_executable(HoroRuntimeUiDocumentTests
        unit/runtime/ui/UiElementCatalogTests.cpp
        unit/runtime/ui/UiElementAuthoringTests.cpp
        unit/runtime/ui/UiStyleAssetTests.cpp
        unit/runtime/ui/UiDocumentTests.cpp
        unit/runtime/ui/UiAssetLoadingTests.cpp
        unit/runtime/ui/UiDocumentSerializationTests.cpp
)
target_compile_features(HoroRuntimeUiDocumentTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiDocumentTests PRIVATE HoroEngine::RuntimeUi nlohmann_json::nlohmann_json)
add_executable(HoroUiTemplateGraphTests unit/ui_templates/UiTemplateDependencyGraphTests.cpp)
target_compile_features(HoroUiTemplateGraphTests PRIVATE cxx_std_20)
target_link_libraries(HoroUiTemplateGraphTests PRIVATE HoroEngine::UiTemplateGraph)
horo_register_catch_test(HoroUiTemplateGraphTests LABELS "unit;runtime_ui;template;headless")
add_executable(HoroUiTemplateInstancesTests
        unit/ui_templates/UiTemplateModelTests.cpp
        unit/ui_templates/UiTemplateExpansionTests.cpp
        unit/ui_templates/UiTemplateDocumentOwnerTests.cpp
        unit/ui_templates/UiTemplateArtifactTests.cpp
        unit/ui_templates/UiTemplateRecordCodecTests.cpp
)
target_compile_features(HoroUiTemplateInstancesTests PRIVATE cxx_std_20)
target_link_libraries(HoroUiTemplateInstancesTests PRIVATE HoroEngine::UiTemplateInstances nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroUiTemplateInstancesTests LABELS "unit;runtime_ui;template;headless")
add_executable(HoroUiTemplateHostTests
        unit/application/UiTemplateInputLeaseTests.cpp
        unit/application/UiTemplateHostCookTests.cpp
        unit/application/UiTemplateHostPublicationFixture.cpp
        unit/application/UiTemplateHostPublicationTests.cpp
        unit/application/UiTemplateHostCompositionTests.cpp
        support/AllocationProbe.cpp)
target_compile_features(HoroUiTemplateHostTests PRIVATE cxx_std_20)
target_include_directories(HoroUiTemplateHostTests PRIVATE "${PROJECT_SOURCE_DIR}/src/application/ui")
target_link_libraries(HoroUiTemplateHostTests PRIVATE HoroEngine::UiTemplateHost HoroEngine::Platform nlohmann_json::nlohmann_json miniz)
horo_register_catch_test(HoroUiTemplateHostTests LABELS "unit;runtime_ui;template;headless")
target_sources(HoroUiTemplateHostPublicHeaderConsumer PRIVATE support/UiTemplateHostPublicContract.cpp)
add_executable(HoroRuntimeUiLocalizationTests
        unit/runtime/ui/UiLocalizationTests.cpp
)
target_compile_features(HoroRuntimeUiLocalizationTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiLocalizationTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiCanvasSpaceTests
        unit/runtime/ui/UiCanvasSpaceTests.cpp
)
target_compile_features(HoroRuntimeUiCanvasSpaceTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiCanvasSpaceTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiDiagnosticsTests
        unit/runtime/ui/UiDiagnosticsTests.cpp
)
target_compile_features(HoroRuntimeUiDiagnosticsTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiDiagnosticsTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiAccessibilityTests
        unit/runtime/ui/UiVisualAccessibilityTests.cpp
        unit/runtime/ui/UiNullAccessibilityBridgeTests.cpp
        unit/runtime/ui/UiAccessibilityReviewTests.cpp
        unit/runtime/ui/UiCaptionTests.cpp
        unit/runtime/ui/UiCaptionRendererTests.cpp
        unit/runtime/ui/UiAccessibilityTests.cpp
        unit/runtime/ui/UiAccessibilityChangesTests.cpp
        unit/runtime/ui/UiAccessibilityDeliveryTests.cpp
)
target_compile_features(HoroRuntimeUiAccessibilityTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiAccessibilityTests PRIVATE HoroEngine::RuntimeUi)
target_link_libraries(HoroRuntimeUiAccessibilityTests PRIVATE HoroEngine::PlatformAccessibility)
add_executable(HoroRuntimeUiAccessibilityPublicHeaderConsumer support/RuntimeUiAccessibilityPublicHeaderConsumer.cpp)
target_compile_features(HoroRuntimeUiAccessibilityPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiAccessibilityPublicHeaderConsumer PRIVATE HoroEngine::RuntimeUi)
add_test(NAME HoroRuntimeUiAccessibilityPublicHeaderConsumer COMMAND HoroRuntimeUiAccessibilityPublicHeaderConsumer)
set_tests_properties(HoroRuntimeUiAccessibilityPublicHeaderConsumer PROPERTIES LABELS "unit;runtime_ui;headless")
add_executable(HoroRuntimeUiElementTreeTests
        unit/runtime/ui/UiElementTreeTests.cpp
)
target_compile_features(HoroRuntimeUiElementTreeTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiElementTreeTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiRenderSnapshotTests
        unit/runtime/ui/UiRenderSnapshotTests.cpp
        unit/runtime/ui/UiRenderPaintEffectsTests.cpp
)
target_compile_features(HoroRuntimeUiRenderSnapshotTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiRenderSnapshotTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiRenderGeometryTests
        unit/runtime/ui/UiRenderGeometryTests.cpp
)
target_compile_features(HoroRuntimeUiRenderGeometryTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiRenderGeometryTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiLayoutTests
        unit/runtime/ui/UiLayoutTests.cpp
)
target_compile_features(HoroRuntimeUiLayoutTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiLayoutTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiLayoutClippingTests
        unit/runtime/ui/UiLayoutClippingTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiLayoutClippingTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiLayoutClippingTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiLayoutClippingTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiTextLayoutTests
        unit/runtime/ui/UiTextLayoutTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiTextLayoutTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiTextLayoutTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiTextLayoutTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiGlyphAtlasTests
        unit/runtime/ui/UiGlyphAtlasTests.cpp
)
target_compile_features(HoroRuntimeUiGlyphAtlasTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiGlyphAtlasTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiAnimationPublicHeaderConsumer support/RuntimeUiAnimationPublicHeaderConsumer.cpp)
target_compile_features(HoroRuntimeUiAnimationPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiAnimationPublicHeaderConsumer PRIVATE HoroEngine::RuntimeUi)
add_test(NAME HoroRuntimeUiAnimationPublicHeaderConsumer COMMAND HoroRuntimeUiAnimationPublicHeaderConsumer)
set_tests_properties(HoroRuntimeUiAnimationPublicHeaderConsumer PROPERTIES LABELS "unit;runtime_ui;headless;public_headers")
add_executable(HoroPresentationClockPublicHeaderConsumer support/PresentationClockPublicHeaderConsumer.cpp)
target_compile_features(HoroPresentationClockPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPresentationClockPublicHeaderConsumer PRIVATE HoroEngine::Runtime)
add_test(NAME HoroPresentationClockPublicHeaderConsumer COMMAND HoroPresentationClockPublicHeaderConsumer)
set_tests_properties(HoroPresentationClockPublicHeaderConsumer PROPERTIES LABELS "unit;runtime;headless;public_headers")
add_executable(HoroRuntimeUiAnimationTests
        unit/runtime/ui/UiAnimationPlaybackTests.cpp
        unit/runtime/ui/UiAnimationMarkerTests.cpp
        unit/runtime/ui/UiAnimationInterpolationTests.cpp
        unit/runtime/ui/UiAnimationIncarnationTests.cpp
        unit/runtime/ui/UiAnimationTrackTests.cpp
)
target_compile_features(HoroRuntimeUiAnimationTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiAnimationTests PRIVATE ${PROJECT_SOURCE_DIR}/src/runtime/ui)
target_link_libraries(HoroRuntimeUiAnimationTests PRIVATE HoroEngine::RuntimeUi HoroRationalDurationInternal)
add_executable(HoroRuntimeUiAnimationIntegrationTests
        unit/runtime/ui/UiAnimationOwnerIntegrationTests.cpp
        unit/runtime/ui/UiAnimationUnassignedStyleTests.cpp
        unit/runtime/ui/UiAnimationServiceSourceTests.cpp
        unit/runtime/ui/UiScenePublicationIntegrationTests.cpp
        unit/runtime/ui/UiAnimationOwnerAsyncIntegrationTests.cpp
        unit/runtime/ui/UiPresentationProfilesTests.cpp
        unit/runtime/ui/UiPresentationProfileDocumentTests.cpp
        unit/runtime/ui/UiLayoutInspectorTests.cpp
        unit/runtime/ui/UiResponsiveOwnerIntegrationTests.cpp
        unit/runtime/ui/UiPointerInputIntegrationTests.cpp
        unit/runtime/ui/UiAnimationOwnerIntegrationFixture.h
        unit/runtime/ui/UiAnimationRouteIntegrationTests.cpp
        unit/runtime/ui/UiAnimationReloadIntegrationTests.cpp
        unit/runtime/ui/UiBindingWriteTestFixture.cpp
        unit/runtime/ui/UiBindingWriteTestAuthority.cpp
        support/AllocationProbe.cpp
        unit/runtime/ui/UiHotReloadTestFixture.cpp)
target_compile_features(HoroRuntimeUiAnimationIntegrationTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiAnimationIntegrationTests PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(HoroRuntimeUiAnimationIntegrationTests PRIVATE HoroEngine::UiAnimationRuntimeIntegration HoroEngine::Platform HoroEngine::RuntimeUiInput nlohmann_json::nlohmann_json)
add_executable(HoroRuntimeUiAnimationIntegrationPublicHeaderConsumer
        support/RuntimeUiAnimationIntegrationPublicHeaderConsumer.cpp)
target_compile_features(HoroRuntimeUiAnimationIntegrationPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiAnimationIntegrationPublicHeaderConsumer PRIVATE HoroEngine::UiAnimationRuntimeIntegration)
add_test(NAME HoroRuntimeUiAnimationIntegrationPublicHeaderConsumer COMMAND HoroRuntimeUiAnimationIntegrationPublicHeaderConsumer)
set_tests_properties(HoroRuntimeUiAnimationIntegrationPublicHeaderConsumer PROPERTIES LABELS "unit;runtime;headless;public_headers;ci-windows")
add_executable(HoroRuntimeUiStyleTests
        unit/runtime/ui/UiStyleTests.cpp
        unit/runtime/ui/UiStyleUnassignedTests.cpp
)
target_compile_features(HoroRuntimeUiStyleTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiStyleTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiThemeTests
        unit/runtime/ui/UiThemeTests.cpp
        unit/runtime/ui/UiThemeAuthoringProjectionTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiThemeTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiThemeTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiThemeTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiThemePublicHeaderConsumer support/RuntimeUiThemePublicHeaderConsumer.cpp)
target_compile_features(HoroRuntimeUiThemePublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiThemePublicHeaderConsumer PRIVATE HoroEngine::RuntimeUi)
add_test(NAME HoroRuntimeUiThemePublicHeaderConsumer COMMAND HoroRuntimeUiThemePublicHeaderConsumer)
set_tests_properties(HoroRuntimeUiThemePublicHeaderConsumer PROPERTIES LABELS "unit;runtime_ui;headless;public_headers")
add_executable(HoroRuntimeUiHitTestingTests
        unit/runtime/ui/UiHitTestingTests.cpp
        unit/runtime/ui/UiPointerInteractionTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiHitTestingTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiHitTestingTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiHitTestingTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiEventDispatchTests
        unit/runtime/ui/UiEventDispatchTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiEventDispatchTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiEventDispatchTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiEventDispatchTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiPointerCaptureTests
        unit/runtime/ui/UiPointerCaptureTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiPointerCaptureTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiPointerCaptureTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiPointerCaptureTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiActionsTests
        unit/runtime/ui/UiActionsTests.cpp
        unit/runtime/ui/UiAsyncActionsTests.cpp
        unit/runtime/ui/UiAsyncActionLifetimeTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiActionsTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiActionsTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiActionsTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiFeedbackTests
        unit/runtime/ui/UiFeedbackTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiFeedbackTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiFeedbackTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiFeedbackTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiFeedbackPublicHeaderConsumer support/RuntimeUiFeedbackPublicHeaderConsumer.cpp)
target_compile_features(HoroRuntimeUiFeedbackPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiFeedbackPublicHeaderConsumer PRIVATE HoroEngine::RuntimeUi)
add_test(NAME HoroRuntimeUiFeedbackPublicHeaderConsumer COMMAND HoroRuntimeUiFeedbackPublicHeaderConsumer)
set_tests_properties(HoroRuntimeUiFeedbackPublicHeaderConsumer PROPERTIES LABELS "unit;runtime_ui;headless")
add_executable(HoroRuntimeUiScreenStackTests
        unit/runtime/ui/UiScreenStackTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiScreenStackTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiScreenStackTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiScreenStackTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiFocusGraphTests
        unit/runtime/ui/UiFocusGraphTests.cpp
        unit/runtime/ui/UiFocusSpatialNavigationTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiFocusGraphTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiFocusGraphTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiFocusGraphTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiControlsTests
        unit/runtime/ui/UiControlsTests.cpp
        unit/runtime/ui/UiTextEditingTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiControlsTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiControlsTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiControlsTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiTextShapingTests
        unit/runtime/ui/UiTextShapingTests.cpp
)
target_compile_features(HoroRuntimeUiTextShapingTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiTextShapingTests PRIVATE HoroEngine::RuntimeUi)
add_executable(HoroRuntimeUiTextUnicodeTests
        unit/runtime/ui/UiTextUnicodeTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiTextUnicodeTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiTextUnicodeTests PRIVATE HoroEngine::RuntimeUi)
target_include_directories(HoroRuntimeUiTextUnicodeTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(HoroRuntimeUiTextUnicodeTests PRIVATE HORO_UNICODE_DATA_FILE="${HORO_UNICODE_DATA_FILE}")
add_executable(HoroRuntimeUiUnicodeStartupTests unit/runtime/ui/UiTextUnicodeStartupTests.cpp)
target_compile_features(HoroRuntimeUiUnicodeStartupTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiUnicodeStartupTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiUnicodeStartupTests PRIVATE HoroEngine::RuntimeUi HoroThirdParty::Unicode)
target_compile_definitions(HoroRuntimeUiUnicodeStartupTests PRIVATE HORO_UNICODE_DATA_FILE="${HORO_UNICODE_DATA_FILE}")
add_executable(HoroRuntimeUiUnicodeLifecycleTests unit/runtime/ui/UiTextUnicodeLifecycleTests.cpp)
target_compile_features(HoroRuntimeUiUnicodeLifecycleTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiUnicodeLifecycleTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiUnicodeLifecycleTests PRIVATE HoroEngine::RuntimeUi)
target_compile_definitions(HoroRuntimeUiUnicodeLifecycleTests PRIVATE HORO_UNICODE_DATA_FILE="${HORO_UNICODE_DATA_FILE}")
add_executable(HoroRuntimeSaveArchiveMetadataTests
        unit/runtime/save/SaveArchiveMetadataTests.cpp
)
target_compile_features(HoroRuntimeSaveArchiveMetadataTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveArchiveMetadataTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveArchiveFramingTests
        unit/runtime/save/SaveArchiveFramingTests.cpp
)
target_compile_features(HoroRuntimeSaveArchiveFramingTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveArchiveFramingTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveArchiveFinalizationTests
        unit/runtime/save/SaveArchiveFinalizationTests.cpp
)
target_compile_features(HoroRuntimeSaveArchiveFinalizationTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveArchiveFinalizationTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveArchiveReaderTests
        unit/runtime/save/SaveArchiveReaderTests.cpp
        unit/runtime/save/SaveArchiveContainerWriterTests.cpp
        unit/runtime/save/SaveArchiveRecordStagingTests.cpp
)
target_compile_features(HoroRuntimeSaveArchiveReaderTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveArchiveReaderTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveArchiveProtectionTests
        unit/runtime/save/SaveArchiveProtectionTests.cpp
)
target_compile_features(HoroRuntimeSaveArchiveProtectionTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveArchiveProtectionTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveMigrationTests
        unit/runtime/save/SaveMigrationTests.cpp
        unit/runtime/save/SaveMigrationRecordTests.cpp
)
target_compile_features(HoroRuntimeSaveMigrationTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveMigrationTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveCanonicalCodecTests
        unit/runtime/save/SaveCanonicalCodecTests.cpp
        unit/runtime/save/SaveSceneCanonicalStateTests.cpp
)
target_compile_features(HoroRuntimeSaveCanonicalCodecTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveCanonicalCodecTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveReferenceTests
        unit/runtime/save/SaveReferenceTests.cpp
)
target_compile_features(HoroRuntimeSaveReferenceTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveReferenceTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveSlotMetadataTests
        unit/runtime/save/SaveSlotMetadataTests.cpp
        unit/runtime/save/SaveThumbnailCaptureTests.cpp
        unit/runtime/save/SaveThumbnailArchiveTests.cpp
)
target_compile_features(HoroRuntimeSaveSlotMetadataTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveSlotMetadataTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveSlotIndexTests
        unit/runtime/save/SaveSlotIndexTests.cpp
)
target_compile_features(HoroRuntimeSaveSlotIndexTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveSlotIndexTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveCloudRevisionMetadataTests
        unit/runtime/save/SaveCloudRevisionMetadataTests.cpp
)
target_compile_features(HoroRuntimeSaveCloudRevisionMetadataTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveCloudRevisionMetadataTests PRIVATE HoroSaveCloudTransport HoroEngine::PlatformImmutableFileStorage)
target_include_directories(HoroRuntimeSaveCloudRevisionMetadataTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/unit/platform_services ${CMAKE_CURRENT_SOURCE_DIR}/support)
add_executable(HoroRuntimeSaveManagerProjectionTests
        unit/runtime/save/SaveManagerProjectionTests.cpp
)
target_compile_features(HoroRuntimeSaveManagerProjectionTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveManagerProjectionTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveOperationTests
        support/AllocationProbe.cpp
        unit/runtime/save/SaveOperationTests.cpp
        unit/runtime/save/EditorPlaySaveFailurePublicationTests.cpp
)
target_compile_features(HoroRuntimeSaveOperationTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeSaveOperationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# One deliberate noninstalled host contract; public Runtime owns the operation API.
set(_horo_save_failure_test_headers "${CMAKE_CURRENT_BINARY_DIR}/play-save-failure-test-headers")
configure_file("${PROJECT_SOURCE_DIR}/apps/HoroEditor/composition/play/save/EditorPlaySaveFailurePublication.h"
    "${_horo_save_failure_test_headers}/EditorPlaySaveFailurePublication.h" COPYONLY)
target_include_directories(HoroRuntimeSaveOperationTests PRIVATE
    "${_horo_save_failure_test_headers}" "${PROJECT_SOURCE_DIR}/tests/support")
target_link_libraries(HoroRuntimeSaveOperationTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveParticipationTests
        unit/runtime/save/SaveParticipationTests.cpp
)
target_compile_features(HoroRuntimeSaveParticipationTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveParticipationTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimePersistentEntityIdentityTests
        unit/runtime/scene/PersistentEntityIdentityTests.cpp
)
target_compile_features(HoroRuntimePersistentEntityIdentityTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimePersistentEntityIdentityTests PRIVATE HoroEngine::RuntimeScene)
add_executable(HoroRuntimeSaveableComponentStateTests
        unit/runtime/scene/SaveableComponentStateTests.cpp
)
target_compile_features(HoroRuntimeSaveableComponentStateTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveableComponentStateTests PRIVATE HoroEngine::RuntimeScene)
add_executable(HoroRuntimeRestoreReferenceTests
        unit/runtime/scene/SceneRestoreBundleTests.cpp
        unit/runtime/scene/RestoreReferenceGraphTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeRestoreReferenceTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeRestoreReferenceTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroRuntimeRestoreReferenceTests PRIVATE HoroEngine::RuntimeScene HoroEngine::GameplayRuntime)
add_executable(HoroSceneRuntimeSaveHandoffTests
        unit/runtime/scene/SceneRuntimeSaveHandoffTests.cpp)
target_compile_features(HoroSceneRuntimeSaveHandoffTests PRIVATE cxx_std_20)
target_link_libraries(HoroSceneRuntimeSaveHandoffTests PRIVATE
        HoroEngine::Runtime HoroEngine::RuntimeScene HoroEngine::GameplayRuntime)
horo_register_catch_test(HoroSceneRuntimeSaveHandoffTests LABELS "unit;save;scene;headless")
add_executable(HoroEditorPlaySaveCaptureTests unit/editor/EditorPlaySaveCaptureTests.cpp)
target_compile_features(HoroEditorPlaySaveCaptureTests PRIVATE cxx_std_20)
target_link_libraries(HoroEditorPlaySaveCaptureTests PRIVATE HoroEditorPlaySaveHostInternal Catch2::Catch2WithMain)
horo_register_catch_test(HoroEditorPlaySaveCaptureTests LABELS "unit;editor;save;scene;headless")
set(_horo_play_save_test_headers "${CMAKE_CURRENT_BINARY_DIR}/editor_play_save_test_headers")
file(MAKE_DIRECTORY "${_horo_play_save_test_headers}")
foreach(header SaveFilesystemTestSupport.h SaveTestUtils.h)
    file(GENERATE OUTPUT "${_horo_play_save_test_headers}/${header}"
        CONTENT "#pragma once\n#include \"${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/save/${header}\"\n")
endforeach()
add_executable(HoroEditorPlaySaveHostTests unit/editor/EditorPlaySaveHostTests.cpp)
if (TARGET HoroEditorWorkspaceControllerTests)
    target_include_directories(HoroEditorWorkspaceControllerTests PRIVATE "${_horo_play_save_test_headers}")
endif()
target_compile_features(HoroEditorPlaySaveHostTests PRIVATE cxx_std_20)
target_include_directories(HoroEditorPlaySaveHostTests PRIVATE "${_horo_play_save_test_headers}")
target_link_libraries(HoroEditorPlaySaveHostTests PRIVATE
    HoroEditorPlaySaveHostInternal HoroEngine::Platform Catch2::Catch2WithMain)
horo_register_catch_test(HoroEditorPlaySaveHostTests LABELS "unit;editor;save;scene;headless")
add_executable(HoroEditorPlaySaveRetirementTests unit/editor/EditorPlaySaveRetirementTests.cpp)
target_compile_features(HoroEditorPlaySaveRetirementTests PRIVATE cxx_std_20)
target_link_libraries(HoroEditorPlaySaveRetirementTests PRIVATE
    HoroEngine::EditorServices HoroEditorPlaySceneHostInternal Catch2::Catch2WithMain)
horo_register_catch_test(HoroEditorPlaySaveRetirementTests LABELS "unit;editor;save;scene;headless")
add_executable(HoroRestoreReferenceApiPublicHeaderConsumer support/RestoreReferenceApiPublicHeaderConsumer.cpp)
add_executable(HoroGameplayBehaviorRestorePublicHeaderConsumer support/GameplayBehaviorRestorePublicHeaderConsumer.cpp)
target_compile_features(HoroGameplayBehaviorRestorePublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroGameplayBehaviorRestorePublicHeaderConsumer PRIVATE HoroEngine::GameplayApi)
add_test(NAME HoroGameplayBehaviorRestorePublicHeaderConsumer COMMAND HoroGameplayBehaviorRestorePublicHeaderConsumer)
set_tests_properties(HoroGameplayBehaviorRestorePublicHeaderConsumer PROPERTIES LABELS "unit;gameplay;save;headless;public_headers")
target_compile_features(HoroRestoreReferenceApiPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroRestoreReferenceApiPublicHeaderConsumer PRIVATE HoroEngine::GameplayApi)
add_test(NAME HoroRestoreReferenceApiPublicHeaderConsumer COMMAND HoroRestoreReferenceApiPublicHeaderConsumer)
set_tests_properties(HoroRestoreReferenceApiPublicHeaderConsumer PROPERTIES LABELS "unit;save;headless")
add_executable(HoroSceneRestoreBundlePublicHeaderConsumer support/SceneRestoreBundlePublicHeaderConsumer.cpp)
target_compile_features(HoroSceneRestoreBundlePublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroSceneRestoreBundlePublicHeaderConsumer PRIVATE HoroEngine::RuntimeScene)
add_test(NAME HoroSceneRestoreBundlePublicHeaderConsumer COMMAND HoroSceneRestoreBundlePublicHeaderConsumer)
set_tests_properties(HoroSceneRestoreBundlePublicHeaderConsumer PROPERTIES LABELS "unit;save;headless")
add_executable(HoroRuntimeSaveStorageAdapterTests
        unit/runtime/save/SaveStorageAdapterTests.cpp
)
target_compile_features(HoroRuntimeSaveStorageAdapterTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveStorageAdapterTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveStoragePolicyTests
        unit/runtime/save/SaveStoragePolicyTests.cpp
)
target_compile_features(HoroRuntimeSaveStoragePolicyTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeSaveStoragePolicyTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeSaveStoragePolicyTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveCommandsTests unit/runtime/save/SaveCommandsTests.cpp)
target_compile_features(HoroRuntimeSaveCommandsTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeSaveCommandsTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeSaveCommandsTests PRIVATE HoroEngine::Runtime)

add_executable(HoroSaveCommandsPublicHeaderConsumer support/SaveCommandsPublicHeaderConsumer.cpp)
target_compile_features(HoroSaveCommandsPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroSaveCommandsPublicHeaderConsumer PRIVATE HoroEngine::Runtime)
add_test(NAME HoroSaveCommandsPublicHeaderConsumer COMMAND HoroSaveCommandsPublicHeaderConsumer)
set_tests_properties(HoroSaveCommandsPublicHeaderConsumer PROPERTIES LABELS "unit;save;headless")

add_executable(HoroRuntimeSaveOperationArbiterTests
        unit/runtime/save/SaveOperationArbiterTests.cpp
        unit/runtime/save/SaveOperationRetryTests.cpp
)
target_compile_features(HoroRuntimeSaveOperationArbiterTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeSaveOperationArbiterTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeSaveOperationArbiterTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveSlotCommitTransactionTests
        unit/runtime/save/SaveSlotCommitTransactionTests.cpp
)
target_compile_features(HoroRuntimeSaveSlotCommitTransactionTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveSlotCommitTransactionTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveSlotLifecycleTests
        support/AllocationProbe.cpp
        unit/runtime/save/SaveSlotLifecycleAllocationTests.cpp
        unit/runtime/save/SaveSlotLifecycleTests.cpp
        unit/runtime/save/SaveSlotLifecycleFailureTests.cpp
        unit/runtime/save/SaveSlotRetentionTests.cpp
        unit/runtime/save/SaveSlotRetentionFailureTests.cpp
)
target_compile_features(HoroRuntimeSaveSlotLifecycleTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveSlotLifecycleTests PRIVATE HoroEngine::Runtime nlohmann_json::nlohmann_json)
add_executable(HoroSaveSlotLifecyclePublicHeaderConsumer support/SaveSlotLifecyclePublicHeaderConsumer.cpp)
target_compile_features(HoroSaveSlotLifecyclePublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroSaveSlotLifecyclePublicHeaderConsumer PRIVATE HoroEngine::Runtime)
add_test(NAME HoroSaveSlotLifecyclePublicHeaderConsumer COMMAND HoroSaveSlotLifecyclePublicHeaderConsumer)
set_tests_properties(HoroSaveSlotLifecyclePublicHeaderConsumer PROPERTIES LABELS "unit;runtime;save")
add_executable(HoroRuntimeSaveSlotRecoveryTests
        unit/runtime/save/SaveSlotRecoveryTests.cpp
)
target_compile_features(HoroRuntimeSaveSlotRecoveryTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveSlotRecoveryTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveSafePointCoordinatorTests
        unit/runtime/save/SaveSafePointCoordinatorTests.cpp
        unit/runtime/save/SaveCaptureBarrierTests.cpp
        unit/runtime/save/SaveFoundationQualificationTests.cpp
)
target_compile_features(HoroRuntimeSaveSafePointCoordinatorTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeSaveSafePointCoordinatorTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroRuntimeSaveSafePointCoordinatorTests PRIVATE HoroEngine::Runtime)

add_executable(HoroSaveGameplayCheckpointPublicHeaderConsumer support/SaveGameplayCheckpointPublicHeaderConsumer.cpp)
target_compile_features(HoroSaveGameplayCheckpointPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroSaveGameplayCheckpointPublicHeaderConsumer PRIVATE HoroEngine::Runtime)
add_test(NAME HoroSaveGameplayCheckpointPublicHeaderConsumer COMMAND HoroSaveGameplayCheckpointPublicHeaderConsumer)
set_tests_properties(HoroSaveGameplayCheckpointPublicHeaderConsumer PROPERTIES LABELS "unit;save;headless;ci-windows")

add_executable(HoroSaveThumbnailCapturePublicHeaderConsumer support/SaveThumbnailCapturePublicHeaderConsumer.cpp)
target_compile_features(HoroSaveThumbnailCapturePublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroSaveThumbnailCapturePublicHeaderConsumer PRIVATE HoroEngine::Runtime)
add_test(NAME HoroSaveThumbnailCapturePublicHeaderConsumer COMMAND HoroSaveThumbnailCapturePublicHeaderConsumer)
set_tests_properties(HoroSaveThumbnailCapturePublicHeaderConsumer PROPERTIES LABELS "unit;save;headless")

add_executable(HoroSaveCaptureBarrierPublicHeaderConsumer support/SaveCaptureBarrierPublicHeaderConsumer.cpp)
target_compile_features(HoroSaveCaptureBarrierPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroSaveCaptureBarrierPublicHeaderConsumer PRIVATE HoroEngine::Runtime)
add_test(NAME HoroSaveCaptureBarrierPublicHeaderConsumer COMMAND HoroSaveCaptureBarrierPublicHeaderConsumer)
set_tests_properties(HoroSaveCaptureBarrierPublicHeaderConsumer PROPERTIES LABELS "unit;save;headless")

add_executable(HoroRuntimeSaveAutosaveSchedulerTests
        support/AllocationProbe.cpp
        unit/runtime/save/SaveAutosaveSchedulerTests.cpp
        unit/runtime/save/SaveAutosaveIntegrationTests.cpp
        unit/runtime/save/SaveAutosaveRetryTests.cpp
)
target_compile_features(HoroRuntimeSaveAutosaveSchedulerTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeSaveAutosaveSchedulerTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroRuntimeSaveAutosaveSchedulerTests PRIVATE HoroEngine::Runtime)

add_executable(HoroRuntimeSaveEventTriggersTests
        unit/runtime/save/SaveEventTriggersTests.cpp
        unit/runtime/save/SaveEventTransitionTests.cpp
)
target_compile_features(HoroRuntimeSaveEventTriggersTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeSaveEventTriggersTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroRuntimeSaveEventTriggersTests PRIVATE HoroEngine::Runtime)

add_executable(HoroSaveEventTriggersPublicHeaderConsumer support/SaveEventTriggersPublicHeaderConsumer.cpp)
target_compile_features(HoroSaveEventTriggersPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroSaveEventTriggersPublicHeaderConsumer PRIVATE HoroEngine::Runtime)
add_test(NAME HoroSaveEventTriggersPublicHeaderConsumer COMMAND HoroSaveEventTriggersPublicHeaderConsumer)
set_tests_properties(HoroSaveEventTriggersPublicHeaderConsumer PROPERTIES LABELS "unit;save;headless;ci-windows")

add_executable(HoroSaveAutosavePublicHeaderConsumer support/SaveAutosavePublicHeaderConsumer.cpp)
target_compile_features(HoroSaveAutosavePublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroSaveAutosavePublicHeaderConsumer PRIVATE HoroEngine::Runtime)
add_test(NAME HoroSaveAutosavePublicHeaderConsumer COMMAND HoroSaveAutosavePublicHeaderConsumer)
set_tests_properties(HoroSaveAutosavePublicHeaderConsumer PROPERTIES LABELS "unit;save;headless")

add_executable(HoroRuntimeSaveProjectPolicyTests
        unit/runtime/save/SaveProjectPolicyTests.cpp
)
target_compile_features(HoroRuntimeSaveProjectPolicyTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveProjectPolicyTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSaveTestCompositionsTests
        unit/runtime/save/SaveTestCompositionsTests.cpp
)
target_compile_features(HoroRuntimeSaveTestCompositionsTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeSaveTestCompositionsTests PRIVATE HoroEngine::Runtime)
add_executable(HoroRuntimeSceneTests
        unit/runtime/scene/RuntimeSceneIdentityCursorTests.cpp
        unit/runtime/scene/AudioSceneExtractionTests.cpp
        unit/runtime/scene/NavigationSceneComponentsTests.cpp
        unit/runtime/scene/NavigationSceneSourcesTests.cpp
        unit/runtime/scene/NavigationSceneActivationTests.cpp
        unit/runtime/scene/SceneInitialPlacementTests.cpp
        unit/runtime/scene/NavigationSceneLinkCaptureTests.cpp
        unit/runtime/scene/PhysicsSceneComponentsTests.cpp
        unit/runtime/scene/RuntimeSceneLifecycleTests.cpp
        unit/runtime/scene/RuntimeSceneRetirementTests.cpp
        unit/runtime/scene/RuntimeSceneTests.cpp
        unit/runtime/scene/RuntimeSceneConstructionTests.cpp
        unit/runtime/scene/RuntimeScenePublicationReceiptTests.cpp
        unit/runtime/scene/SceneInstancesTests.cpp
        unit/runtime/scene/RuntimeSceneGroupReferenceTests.cpp
)
target_sources(HoroRuntimeScenePublicHeaderConsumer PRIVATE support/AudioScenePublicContract.cpp)
target_sources(HoroRuntimeScenePublicHeaderConsumer PRIVATE support/SceneRetirementPublicContract.cpp)
target_compile_features(HoroRuntimeSceneTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeSceneTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroRuntimeSceneTests PRIVATE HoroEngine::NavigationSceneIntegration HoroEngine::RuntimeScene)
add_executable(HoroRuntimeSceneCellPayloadTests
    unit/runtime/scene/RuntimeSceneCellPayloadTests.cpp
    unit/runtime/scene/RuntimeSceneCellLayersTests.cpp
    unit/runtime/scene/RuntimeSceneCellAttachmentTests.cpp
    unit/runtime/scene/RuntimeSceneCellAssetAttachmentTests.cpp
    unit/runtime/scene/IncrementalSceneCellCookTests.cpp
    unit/runtime/scene/WorldBuildValidationTests.cpp
    unit/runtime/scene/SceneCellContentHasherTests.cpp
    unit/runtime/scene/SceneCellPayloadCodecTests.cpp
)
target_compile_features(HoroRuntimeSceneCellPayloadTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeSceneCellPayloadTests PRIVATE ${PROJECT_SOURCE_DIR}/src/runtime/scene)
target_link_libraries(HoroRuntimeSceneCellPayloadTests PRIVATE HoroEngine::AISceneIntegration HoroEngine::SceneCellPayload)
target_compile_definitions(HoroRuntimeSceneCellPayloadTests PRIVATE HORO_TEST_PHYSICS_NATIVE=$<BOOL:${HORO_BUILD_PHYSICS_NATIVE}>)
if(HORO_BUILD_PHYSICS_NATIVE)
    target_link_libraries(HoroRuntimeSceneCellPayloadTests PRIVATE HoroEngine::AISightIntegration)
endif()
horo_register_catch_test(HoroRuntimeSceneCellPayloadTests LABELS "unit;scene;world_streaming;headless")
target_sources(HoroSceneCellPayloadPublicHeaderConsumer PRIVATE support/SceneCellPayloadPublicHeaderConsumer.cpp)
add_executable(HoroRuntimeSavedSceneBootstrapTests
        unit/runtime/scene/SavedSceneBootstrapTests.cpp
        unit/runtime/scene/SaveContentRequirementsTests.cpp
        unit/runtime/scene/SaveContentWorldTests.cpp
        unit/runtime/scene/SaveContentRetentionTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeSavedSceneBootstrapTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeSavedSceneBootstrapTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroRuntimeSavedSceneBootstrapTests PRIVATE HoroEngine::RuntimeScene)
add_executable(HoroAssetLoadResultAllocationTests
        unit/runtime/assets/AssetLoadResultAllocationTests.cpp
        support/AllocationProbe.cpp
)
target_include_directories(HoroAssetLoadResultAllocationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroAssetLoadResultAllocationTests PRIVATE HoroEngine::Assets)
horo_register_catch_test(HoroAssetLoadResultAllocationTests LABELS "unit;assets;headless;allocation")

add_executable(HoroAssetIdAllocationTests
        unit/runtime/assets/AssetIdAllocationTests.cpp
        support/AllocationProbe.cpp
)
target_include_directories(HoroAssetIdAllocationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroAssetIdAllocationTests PRIVATE HoroEngine::Assets)
horo_register_catch_test(HoroAssetIdAllocationTests LABELS "unit;assets;headless;allocation")

add_executable(HoroAssetRegistryTests
        unit/runtime/assets/AssetRegistryTests.cpp
)
target_compile_features(HoroAssetRegistryTests PRIVATE cxx_std_20)
target_link_libraries(HoroAssetRegistryTests PRIVATE HoroEngine::Assets)
add_executable(HoroAssetPayloadReleaseOrderTests unit/runtime/assets/AssetPayloadReleaseOrderTests.cpp)
target_compile_features(HoroAssetPayloadReleaseOrderTests PRIVATE cxx_std_20)
target_link_libraries(HoroAssetPayloadReleaseOrderTests PRIVATE HoroEngine::Assets Threads::Threads)
add_test(NAME HoroAssetPayloadReleaseOrderTests COMMAND HoroAssetPayloadReleaseOrderTests)
set_tests_properties(HoroAssetPayloadReleaseOrderTests PROPERTIES LABELS "unit;assets;headless;allocation;lifecycle" TIMEOUT 30)

add_executable(HoroAssetProviderTests
        unit/runtime/assets/AssetProviderTests.cpp
        unit/runtime/assets/AssetPayloadCacheTests.cpp
)
target_compile_features(HoroAssetProviderTests PRIVATE cxx_std_20)
target_include_directories(HoroAssetProviderTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/runtime/assets/runtime_provider
)
target_link_libraries(HoroAssetProviderTests PRIVATE HoroEngine::Assets HoroEngine::Platform)
add_executable(HoroAssetPreviewServiceTests
        unit/runtime/assets/AssetPreviewServiceTests.cpp
        unit/runtime/assets/AssetPreviewRevisionTests.cpp
)
target_compile_features(HoroAssetPreviewServiceTests PRIVATE cxx_std_20)
target_link_libraries(HoroAssetPreviewServiceTests PRIVATE HoroEngine::Assets)
horo_register_catch_test(HoroAssetPreviewServiceTests LABELS "assets;preview;headless")
add_executable(HoroAssetCookTests
        unit/runtime/assets/AssetCookContractTests.cpp
)
target_compile_features(HoroAssetCookTests PRIVATE cxx_std_20)
target_link_libraries(HoroAssetCookTests PRIVATE HoroEngine::Assets)
add_executable(HoroAssetChunkPlanTests
        unit/runtime/assets/AssetChunkPlanTests.cpp
        unit/runtime/assets/AssetArchiveTests.cpp)
target_link_libraries(HoroAssetChunkPlanTests PRIVATE HoroEngine::Assets HoroEngine::Platform)
horo_register_catch_test(HoroAssetChunkPlanTests LABELS "assets;release;headless")
add_executable(HoroCookCatalogTests
        unit/runtime/assets/CookCatalogTests.cpp
)
target_compile_features(HoroCookCatalogTests PRIVATE cxx_std_20)
target_link_libraries(HoroCookCatalogTests PRIVATE HoroEngine::Assets)
add_executable(HoroHeadlessNullCookerTests
        unit/runtime/assets/HeadlessNullCookerTests.cpp
)
target_compile_features(HoroHeadlessNullCookerTests PRIVATE cxx_std_20)
target_link_libraries(HoroHeadlessNullCookerTests PRIVATE HoroEngine::Assets)
target_include_directories(HoroHeadlessNullCookerTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/runtime/assets/cooker/builtin
)
add_executable(HoroAssetCookCacheTests
        unit/runtime/assets/AssetCookCacheTests.cpp
)
target_compile_features(HoroAssetCookCacheTests PRIVATE cxx_std_20)
target_link_libraries(HoroAssetCookCacheTests PRIVATE HoroEngine::Assets)
add_executable(HoroAssetCookOutputTests
        unit/runtime/assets/AssetCookOutputTests.cpp
        unit/runtime/assets/AssetCookPublicationTests.cpp
        unit/runtime/assets/AssetCookReadAuthorityTests.cpp
)
target_compile_features(HoroAssetCookOutputTests PRIVATE cxx_std_20)
target_link_libraries(HoroAssetCookOutputTests PRIVATE HoroEngine::Assets HoroEngine::Platform)
target_include_directories(HoroAssetCookOutputTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
add_executable(HoroAssetCookServiceTests
        unit/runtime/assets/AssetCookServiceTests.cpp
        unit/runtime/assets/AssetCookServicePublicationTests.cpp
        unit/runtime/assets/AssetCookInputSnapshotTests.cpp
)
target_compile_features(HoroAssetCookServiceTests PRIVATE cxx_std_20)
target_link_libraries(HoroAssetCookServiceTests PRIVATE HoroEngine::Assets HoroEngine::Foundation HoroEngine::Platform)
target_include_directories(HoroAssetCookServiceTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/runtime/assets/cooker/builtin
        ${PROJECT_SOURCE_DIR}/tests/support
)
add_executable(HoroAssetCookIntegrationTests
        integration/assets/AssetCookIntegrationTests.cpp
)
target_compile_features(HoroAssetCookIntegrationTests PRIVATE cxx_std_20)
target_compile_definitions(HoroAssetCookIntegrationTests PRIVATE PROJECT_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(HoroAssetCookIntegrationTests PRIVATE HoroEngine::Assets HoroEngine::Foundation HoroEngine::Platform)
target_include_directories(HoroAssetCookIntegrationTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/runtime/assets/cooker/builtin
        ${PROJECT_SOURCE_DIR}/tests/support
)
add_executable(HoroAssetImporterCatalogTests
        unit/runtime/assets/AssetImporterCatalogTests.cpp
)
target_compile_features(HoroAssetImporterCatalogTests PRIVATE cxx_std_20)
target_link_libraries(HoroAssetImporterCatalogTests PRIVATE HoroEngine::Assets)
add_executable(HoroAssetImportOperationTests
        unit/runtime/assets/AssetImportOperationTests.cpp
        unit/runtime/assets/AssetReimportTests.cpp
        unit/runtime/assets/AssetSourceReimportPublicationTests.cpp
)
target_compile_features(HoroAssetImportOperationTests PRIVATE cxx_std_20)
target_include_directories(HoroAssetImportOperationTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroAssetImportOperationTests PRIVATE
        HoroEngine::Assets HoroEngine::Foundation HoroEngine::Platform)
add_executable(HoroObjMeshImporterTests
        unit/runtime/assets/ObjMeshImporterTests.cpp
)
target_compile_features(HoroObjMeshImporterTests PRIVATE cxx_std_20)
target_link_libraries(HoroObjMeshImporterTests PRIVATE HoroEngine::Assets)
target_include_directories(HoroObjMeshImporterTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/runtime/assets/importer/builtin/obj_mesh
)
add_executable(HoroFbxMeshImporterTests
        unit/runtime/assets/FbxMeshImporterTests.cpp
)
target_compile_features(HoroFbxMeshImporterTests PRIVATE cxx_std_20)
target_link_libraries(HoroFbxMeshImporterTests PRIVATE HoroEngine::Assets)
target_compile_definitions(HoroFbxMeshImporterTests PRIVATE
        HORO_UFBX_TEST_DATA_DIR="${ufbx_SOURCE_DIR}/data"
)
target_include_directories(HoroFbxMeshImporterTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/runtime/assets/importer/builtin/fbx_mesh
)
add_executable(HoroModularAssetImportIntegrationTests
        integration/assets/ModularAssetImportIntegrationTests.cpp
)
target_compile_features(HoroModularAssetImportIntegrationTests PRIVATE cxx_std_20)
target_compile_definitions(HoroModularAssetImportIntegrationTests PRIVATE PROJECT_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries(HoroModularAssetImportIntegrationTests PRIVATE HoroEngine::ProjectAssetImportApplication HoroEngine::Assets HoroEngine::Foundation HoroEngine::Platform)
target_include_directories(HoroModularAssetImportIntegrationTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/runtime/assets/cooker/builtin
        ${PROJECT_SOURCE_DIR}/src/runtime/assets/importer
        ${PROJECT_SOURCE_DIR}/tests/support
)
add_executable(HoroExtensionDiscoveryTests
        unit/extensions/DiscoveryPathsTests.cpp
        unit/extensions/DiscoveryPlanTests.cpp
        unit/extensions/DiscoveryRootPolicyTests.cpp
)
target_compile_features(HoroExtensionDiscoveryTests PRIVATE cxx_std_20)
target_include_directories(HoroExtensionDiscoveryTests PRIVATE ${PROJECT_SOURCE_DIR}/src/extensions/discovery)
target_link_libraries(HoroExtensionDiscoveryTests PRIVATE HoroEngine::Extensions Catch2::Catch2WithMain)
add_test(NAME HoroExtensionDiscoveryTests COMMAND HoroExtensionDiscoveryTests)

add_executable(HoroExtensionAbiCConsumer unit/extensions/ExtensionAbiCConsumer.c)
target_sources(HoroExtensionsPublicHeaderConsumer PRIVATE support/EditorActivityPublicContract.cpp support/EditorPagePublicContract.cpp support/EditorInspectorPublicContract.cpp)
target_compile_features(HoroExtensionAbiCConsumer PRIVATE c_std_11)
set_target_properties(HoroExtensionAbiCConsumer PROPERTIES C_EXTENSIONS OFF)
target_link_libraries(HoroExtensionAbiCConsumer PRIVATE HoroEngine::Extensions)
add_test(NAME HoroExtensionAbiCConsumer COMMAND HoroExtensionAbiCConsumer)

# Compile the external plugin source in the root graph against the owning staged
# C ABI headers and generated SDK compatibility contract. The relocated installed
# SDK configure/build/load test above remains the packaging authority.
add_library(HoroExtensionSdkCContract OBJECT cmake/extension_sdk_consumer/ExternalExtension.c)
target_compile_features(HoroExtensionSdkCContract PRIVATE c_std_11)
set_target_properties(HoroExtensionSdkCContract PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
target_link_libraries(HoroExtensionSdkCContract PRIVATE HoroEngine::Extensions)
target_compile_definitions(HoroExtensionSdkCContract PRIVATE
    "HORO_EXTENSION_SDK_ABI_MAJOR=${HORO_EXTENSION_ABI_MAJOR_VERSION}"
    "HORO_EXTENSION_SDK_ABI_PUBLISHED_MINOR=${HORO_EXTENSION_ABI_PUBLISHED_MINOR}"
    "HORO_EXTENSION_SDK_ABI_MIN_HOST_MINOR=${HORO_EXTENSION_ABI_MIN_HOST_MINOR}"
    "HORO_EXTENSION_SDK_ABI_MAX_HOST_MAJOR_EXCLUSIVE=${HORO_EXTENSION_ABI_MAX_HOST_MAJOR_EXCLUSIVE}")
add_dependencies(HoroExtensionAbiCConsumer HoroExtensionSdkCContract)

add_executable(HoroExtensionRetirementPublicHeaderConsumer support/ExtensionRetirementPublicHeaderConsumer.cpp)
target_compile_features(HoroExtensionRetirementPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroExtensionRetirementPublicHeaderConsumer PRIVATE HoroEngine::Extensions)
add_test(NAME HoroExtensionRetirementPublicHeaderConsumer COMMAND HoroExtensionRetirementPublicHeaderConsumer)
set_tests_properties(HoroExtensionRetirementPublicHeaderConsumer PROPERTIES LABELS "unit;extensions;headless")

add_executable(HoroPackagedExtensionActivation helpers/extensions/PackagedExtensionActivation.cpp)
target_compile_features(HoroPackagedExtensionActivation PRIVATE cxx_std_20)
target_include_directories(HoroPackagedExtensionActivation PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroPackagedExtensionActivation PRIVATE HoroEngine::Extensions)

add_test(NAME HoroExtensionManifestValidatorValid
    COMMAND "$<TARGET_FILE:horo-extension-validate>" --json --schema-version 1
        "${PROJECT_SOURCE_DIR}/tests/fixtures/extensions/manifest-validator-valid.json")
set_tests_properties(HoroExtensionManifestValidatorValid PROPERTIES
    LABELS "extensions;sdk;cli"
    PASS_REGULAR_EXPRESSION
        "\\\"valid\\\":true,\\\"schemaVersion\\\":1,\\\"id\\\":\\\"com.horo.fixture.validator\\\"")

add_test(NAME HoroExtensionManifestValidatorInvalid
    COMMAND "${CMAKE_COMMAND}"
        "-DVALIDATOR=$<TARGET_FILE:horo-extension-validate>"
        "-DMANIFEST=${PROJECT_SOURCE_DIR}/tests/fixtures/extensions/manifest-validator-invalid.json"
        -P "${PROJECT_SOURCE_DIR}/tests/cmake/VerifyExtensionValidatorFailure.cmake")
set_tests_properties(HoroExtensionManifestValidatorInvalid PROPERTIES
    LABELS "extensions;sdk;cli")

add_test(NAME HoroExtensionManifestValidatorContracts
    COMMAND "${CMAKE_COMMAND}"
        "-DVALIDATOR=$<TARGET_FILE:horo-extension-validate>"
        "-DTEST_DIRECTORY=${CMAKE_CURRENT_BINARY_DIR}/extension-validator-contracts"
        "-DESCAPED_MANIFEST=${PROJECT_SOURCE_DIR}/tests/fixtures/extensions/manifest-validator-escaped-path.json"
        -P "${PROJECT_SOURCE_DIR}/tests/cmake/VerifyExtensionValidatorContracts.cmake")
set_tests_properties(HoroExtensionManifestValidatorContracts PROPERTIES
    LABELS "extensions;sdk;cli")

add_test(NAME HoroExtensionManifestValidatorRejectsUnknownSchema
    COMMAND "${CMAKE_COMMAND}"
        "-DVALIDATOR=$<TARGET_FILE:horo-extension-validate>"
        "-DMANIFEST=${PROJECT_SOURCE_DIR}/tests/fixtures/extensions/manifest-validator-valid.json"
        -P "${PROJECT_SOURCE_DIR}/tests/cmake/VerifyExtensionValidatorUsageFailure.cmake")
set_tests_properties(HoroExtensionManifestValidatorRejectsUnknownSchema PROPERTIES
    LABELS "extensions;sdk;cli")

add_test(NAME HoroExtensionManifestValidatorIsPackaged
    COMMAND "${CMAKE_COMMAND}"
        "-DVALIDATOR=${HORO_EXTENSION_SDK_PACKAGE_DIR}/bin/horo-extension-validate${CMAKE_EXECUTABLE_SUFFIX}"
        "-DCONFORMANCE=${HORO_EXTENSION_SDK_PACKAGE_DIR}/bin/horo-extension-conformance${CMAKE_EXECUTABLE_SUFFIX}"
        "-DSCHEMA=${HORO_EXTENSION_SDK_PACKAGE_DIR}/share/horo/extension-sdk/extension-manifest-v1.schema.json"
        -P "${PROJECT_SOURCE_DIR}/tests/cmake/VerifyExtensionValidatorPackage.cmake")
set_tests_properties(HoroExtensionManifestValidatorIsPackaged PROPERTIES
    LABELS "extensions;sdk;cli")

add_test(NAME HoroPackageAuthorCommands
    COMMAND "${Python3_EXECUTABLE}"
        "${PROJECT_SOURCE_DIR}/tests/python/test_horo_package_commands.py"
        "${HORO_EXTENSION_SDK_PACKAGE_DIR}"
        "${HORO_EXTENSION_SDK_PACKAGE_DIR}/bin/horo-package${CMAKE_EXECUTABLE_SUFFIX}")
set_tests_properties(HoroPackageAuthorCommands PROPERTIES LABELS "packages;sdk;cli")

add_executable(HoroEditorActivityBoundaryTests
        unit/extensions/EditorActivityBoundaryTests.cpp
        support/AllocationProbe.cpp)
target_compile_features(HoroEditorActivityBoundaryTests PRIVATE cxx_std_20)
target_include_directories(HoroEditorActivityBoundaryTests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/extensions/host ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroEditorActivityBoundaryTests PRIVATE HoroEngine::Extensions Catch2::Catch2WithMain)
add_test(NAME HoroEditorActivityBoundaryTests COMMAND HoroEditorActivityBoundaryTests)
set_tests_properties(HoroEditorActivityBoundaryTests PROPERTIES LABELS "unit;extensions;headless;sonar-coverage;ci-windows")

add_executable(HoroExtensionManagerTests
        support/AllocationProbe.cpp
        unit/extensions/ApplicationCapabilityRegistryTests.cpp
        unit/extensions/ExtensionActivationTransactionTests.cpp
        unit/extensions/ExtensionRetirementTests.cpp
        unit/extensions/ExtensionCapabilityAdmissionTests.cpp
        unit/extensions/ExtensionActivationStateTests.cpp
        unit/extensions/EditorSurfaceDescriptorTests.cpp
        unit/extensions/EditorSvgIconTests.cpp
        unit/extensions/EditorActivityRecoveryTests.cpp
        unit/extensions/EditorActivityHostTests.cpp
        unit/extensions/EditorSurfaceContextTests.cpp
        unit/extensions/EditorSurfaceRecoveryTests.cpp
        unit/extensions/EditorSurfaceRegistryTests.cpp
        unit/extensions/EditorActivityRegistryTests.cpp
        unit/extensions/EditorCommandRegistryTests.cpp
        unit/extensions/EditorUiFormTests.cpp
        unit/extensions/EditorUiCompositionTests.cpp
        unit/extensions/EditorPageDefinitionTests.cpp
        unit/extensions/EditorPageHostTests.cpp
        unit/extensions/EditorPageNativeTests.cpp
        unit/extensions/EditorViewportHostTests.cpp
        unit/extensions/EditorInspectorNativeTests.cpp
        unit/extensions/EditorInspectorDefinitionTests.cpp
        unit/extensions/ExtensionManagerTests.cpp
        unit/extensions/ExtensionManifestParserTests.cpp
        unit/extensions/ScriptExportDescriptorTests.cpp
        unit/extensions/ExtensionModuleResolutionTests.cpp
        unit/extensions/ExtensionAbiValidationTests.cpp
        unit/extensions/ExtensionAbiConformanceTests.cpp
        unit/extensions/ExtensionAbiIntegrationTests.cpp
        unit/extensions/ExternalImporterRegistrationTests.cpp
        integration/extensions/HeadlessExtensionHostTests.cpp
)
add_library(HoroEditorViewportFixture MODULE fixtures/extensions/EditorViewportModule.c)
target_compile_features(HoroEditorViewportFixture PRIVATE c_std_11)
set_target_properties(HoroEditorViewportFixture PROPERTIES C_EXTENSIONS OFF)
target_link_libraries(HoroEditorViewportFixture PRIVATE HoroEngine::Extensions)
add_dependencies(HoroExtensionManagerTests HoroEditorViewportFixture)
target_compile_definitions(HoroExtensionManagerTests PRIVATE HORO_EDITOR_VIEWPORT_FIXTURE="$<TARGET_FILE:HoroEditorViewportFixture>")
add_library(HoroEditorInspectorFixture MODULE fixtures/extensions/EditorInspectorModule.c)
target_compile_features(HoroEditorInspectorFixture PRIVATE c_std_11)
set_target_properties(HoroEditorInspectorFixture PROPERTIES C_EXTENSIONS OFF)
target_link_libraries(HoroEditorInspectorFixture PRIVATE HoroEngine::Extensions)
add_dependencies(HoroExtensionManagerTests HoroEditorInspectorFixture)
target_compile_definitions(HoroExtensionManagerTests PRIVATE HORO_EDITOR_INSPECTOR_FIXTURE="$<TARGET_FILE:HoroEditorInspectorFixture>")
add_library(HoroEditorPageFixture MODULE fixtures/extensions/EditorPageModule.c)
target_compile_features(HoroEditorPageFixture PRIVATE c_std_11)
set_target_properties(HoroEditorPageFixture PROPERTIES C_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(HoroEditorPageFixture PRIVATE /experimental:c11atomics)
endif()
target_link_libraries(HoroEditorPageFixture PRIVATE HoroEngine::Extensions)
add_dependencies(HoroExtensionManagerTests HoroEditorPageFixture)
target_compile_definitions(HoroExtensionManagerTests PRIVATE HORO_EDITOR_PAGE_FIXTURE="$<TARGET_FILE:HoroEditorPageFixture>")

add_library(HoroEditorActivityFixture MODULE fixtures/extensions/EditorActivityModule.c)
target_compile_features(HoroEditorActivityFixture PRIVATE c_std_11)
# MSVC requires explicit opt-in for the C11 atomics used by the deterministic cancellation barrier.
if (MSVC AND CMAKE_C_COMPILER_ID STREQUAL "MSVC")
    target_compile_options(HoroEditorActivityFixture PRIVATE /experimental:c11atomics)
endif ()
set_target_properties(HoroEditorActivityFixture PROPERTIES C_EXTENSIONS OFF)
target_link_libraries(HoroEditorActivityFixture PRIVATE HoroEngine::Extensions)
add_library(HoroEditorCommandFixture MODULE fixtures/extensions/EditorActivityModule.c)
target_compile_features(HoroEditorCommandFixture PRIVATE c_std_11)
target_compile_definitions(HoroEditorCommandFixture PRIVATE HORO_ACTIVITY_COMMAND_FIXTURE=1)
if (MSVC AND CMAKE_C_COMPILER_ID STREQUAL "MSVC")
    target_compile_options(HoroEditorCommandFixture PRIVATE /experimental:c11atomics)
endif ()
set_target_properties(HoroEditorCommandFixture PROPERTIES C_EXTENSIONS OFF)
target_link_libraries(HoroEditorCommandFixture PRIVATE HoroEngine::Extensions)
add_dependencies(HoroExtensionManagerTests HoroEditorCommandFixture)
target_compile_definitions(HoroExtensionManagerTests PRIVATE HORO_EDITOR_COMMAND_FIXTURE="$<TARGET_FILE:HoroEditorCommandFixture>")
add_dependencies(HoroExtensionManagerTests HoroEditorActivityFixture)
if (TARGET HoroGuiScreenHostLifecycleTests)
    add_dependencies(HoroGuiScreenHostLifecycleTests HoroEditorActivityFixture)
    target_compile_definitions(HoroGuiScreenHostLifecycleTests PRIVATE HORO_EDITOR_ACTIVITY_FIXTURE="$<TARGET_FILE:HoroEditorActivityFixture>")
endif ()

if (TARGET HoroExtensionActivityViewTests)
    add_dependencies(HoroExtensionActivityViewTests HoroEditorActivityFixture HoroEditorCommandFixture)
    target_compile_definitions(HoroExtensionActivityViewTests PRIVATE HORO_EDITOR_COMMAND_FIXTURE="$<TARGET_FILE:HoroEditorCommandFixture>")
    target_compile_definitions(HoroExtensionActivityViewTests PRIVATE HORO_EDITOR_ACTIVITY_FIXTURE="$<TARGET_FILE:HoroEditorActivityFixture>")
endif()

target_compile_definitions(HoroExtensionManagerTests PRIVATE HORO_EDITOR_ACTIVITY_FIXTURE="$<TARGET_FILE:HoroEditorActivityFixture>")
foreach(abi_fixture_mode RANGE 0 11)
    set(abi_fixture_target HoroExtensionAbiFixture${abi_fixture_mode})
    add_library(${abi_fixture_target} MODULE fixtures/extensions/AbiModule.c)
    target_compile_features(${abi_fixture_target} PRIVATE c_std_11)
    set_target_properties(${abi_fixture_target} PROPERTIES C_EXTENSIONS OFF)
    target_link_libraries(${abi_fixture_target} PRIVATE HoroEngine::Extensions)
    target_compile_definitions(${abi_fixture_target} PRIVATE HORO_ABI_FIXTURE_MODE=${abi_fixture_mode})
    add_dependencies(HoroExtensionManagerTests ${abi_fixture_target})
    target_compile_definitions(HoroExtensionManagerTests PRIVATE
            HORO_ABI_FIXTURE_${abi_fixture_mode}="$<TARGET_FILE:${abi_fixture_target}>")
endforeach()
add_executable(HoroPackageApplicationTests
    unit/packages/PackageApplicationServiceTests.cpp
    unit/packages/PackageApplicationAdapterTests.cpp
    unit/packages/PackageProjectHostTests.cpp
    unit/packages/PackageCliHostTests.cpp
    "${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host/PackageCliHost.cpp")
target_link_libraries(HoroPackageApplicationTests PRIVATE
    HoroPackageProjectHost HoroEngine::PackageApplication HoroEngine::CliPackageAdapters HoroEngine::McpPackageAdapters
    HoroEngine::ProjectAssetRegistrySource HoroEngine::PlatformProjectReadFiles HoroEngine::ProjectMutationGuard
    HoroEngine::PackageGameplayHost HoroEngine::SceneSource HoroEngine::PrefabAuthoring
    HoroEngine::EditorPackageAdapters HoroEngine::Platform nlohmann_json::nlohmann_json miniz)
target_include_directories(HoroPackageApplicationTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support
    "${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host")
horo_register_catch_test(HoroPackageApplicationTests LABELS "packages;application;cli;mcp;editor;headless")

# Package lifecycle needs a real SDK owner and callback, not every gameplay integration.
horo_add_gameplay_module(HoroPackageGameModule
    MODULE_ID game.tests
    NO_MANIFEST
    INPUT_MANIFEST_OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/HoroPackageGameModule.inputs.txt"
    SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/gameplay_module/PackageGameModule.cpp
)
get_property(HORO_PACKAGE_GAME_MODULE_REVISION_FILE TARGET HoroPackageGameModule PROPERTY HORO_GAMEPLAY_DESCRIPTOR_REVISION_FILE)

add_executable(HoroPackageLifecycleTests unit/packages/PackageLifecycleTests.cpp unit/packages/PackageHybridLifecycleTests.cpp
    unit/packages/PackageGameplayLifecycleTests.cpp unit/packages/PackageEditorPageLifecycleTests.cpp)
target_link_libraries(HoroPackageLifecycleTests PRIVATE HoroEngine::PackageLifecycle HoroEngine::PackageGameplayHost HoroEngine::AISceneIntegration HoroEngine::Platform HoroPackageProjectHost HoroEngine::EditorPackageAdapters nlohmann_json::nlohmann_json miniz)
target_link_libraries(HoroPackageLifecycleTests PRIVATE HoroHostSignatureDocuments HoroEngine::PlatformProjectReadFiles
    HoroEngine::ProjectAssetRegistrySource MbedTLS::mbedcrypto)
target_include_directories(HoroPackageLifecycleTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support ${PROJECT_SOURCE_DIR}/tests/helpers)
add_dependencies(HoroPackageLifecycleTests HoroPackageGameModule HoroExtensionAbiFixture0 HoroExtensionAbiFixture4 HoroExtensionAbiFixture6 HoroEditorActivityFixture HoroEditorPageFixture)
target_compile_definitions(HoroPackageLifecycleTests PRIVATE
    HORO_EDITOR_PAGE_FIXTURE="$<TARGET_FILE:HoroEditorPageFixture>"
    HORO_TEST_GAME_MODULE_PATH="$<TARGET_FILE:HoroPackageGameModule>"
    HORO_TEST_GAME_MODULE_REVISION_PATH="${HORO_PACKAGE_GAME_MODULE_REVISION_FILE}"
        HORO_EDITOR_ACTIVITY_FIXTURE="$<TARGET_FILE:HoroEditorActivityFixture>"
    HORO_PACKAGE_NATIVE_FIXTURE="$<TARGET_FILE:HoroExtensionAbiFixture4>"
    HORO_PACKAGE_EMPTY_FIXTURE="$<TARGET_FILE:HoroExtensionAbiFixture0>"
    HORO_PACKAGE_FAILING_FIXTURE="$<TARGET_FILE:HoroExtensionAbiFixture6>")
horo_register_catch_test(HoroPackageLifecycleTests LABELS "packages;extensions;headless")
add_library(HoroPackageHostSurfacePublicHeaderConsumer OBJECT support/PackageHostPublicHeaderConsumer.cpp)
target_link_libraries(HoroPackageHostSurfacePublicHeaderConsumer PRIVATE HoroEngine::PackageGameplayHost)

add_library(HoroExtensionAbiMissingLoadFixture MODULE fixtures/extensions/AbiModuleMissingLoad.c)
target_compile_features(HoroExtensionAbiMissingLoadFixture PRIVATE c_std_11)
set_target_properties(HoroExtensionAbiMissingLoadFixture PROPERTIES C_EXTENSIONS OFF)
target_link_libraries(HoroExtensionAbiMissingLoadFixture PRIVATE HoroEngine::Extensions)
add_dependencies(HoroExtensionManagerTests HoroExtensionAbiMissingLoadFixture)
target_compile_definitions(HoroExtensionManagerTests PRIVATE
        HORO_ABI_MISSING_LOAD_FIXTURE="$<TARGET_FILE:HoroExtensionAbiMissingLoadFixture>")
foreach(abi_cleanup_fixture_mode RANGE 0 2)
    set(abi_cleanup_fixture_target HoroExtensionAbiCleanupFixture${abi_cleanup_fixture_mode})
    add_library(${abi_cleanup_fixture_target} MODULE fixtures/extensions/AbiCleanupModule.cpp)
    target_compile_features(${abi_cleanup_fixture_target} PRIVATE cxx_std_20)
    target_link_libraries(${abi_cleanup_fixture_target} PRIVATE HoroEngine::Extensions)
    target_compile_definitions(${abi_cleanup_fixture_target} PRIVATE HORO_ABI_CLEANUP_FIXTURE_MODE=${abi_cleanup_fixture_mode})
    add_dependencies(HoroExtensionManagerTests ${abi_cleanup_fixture_target})
    target_compile_definitions(HoroExtensionManagerTests PRIVATE
            HORO_ABI_CLEANUP_FIXTURE_${abi_cleanup_fixture_mode}="$<TARGET_FILE:${abi_cleanup_fixture_target}>")
endforeach()
add_dependencies(HoroExtensionManagerTests horo-extension-conformance)
foreach(abi_hostile_fixture_mode RANGE 0 7)
    set(abi_hostile_fixture_target HoroExtensionAbiHostileFixture${abi_hostile_fixture_mode})
    add_library(${abi_hostile_fixture_target} MODULE fixtures/extensions/AbiHostileModule.cpp)
    target_compile_features(${abi_hostile_fixture_target} PRIVATE cxx_std_20)
    target_link_libraries(${abi_hostile_fixture_target} PRIVATE HoroEngine::Extensions)
    target_compile_definitions(${abi_hostile_fixture_target} PRIVATE HORO_ABI_HOSTILE_FIXTURE_MODE=${abi_hostile_fixture_mode})
    add_dependencies(HoroExtensionManagerTests ${abi_hostile_fixture_target})
    target_compile_definitions(HoroExtensionManagerTests PRIVATE
            HORO_ABI_HOSTILE_FIXTURE_${abi_hostile_fixture_mode}="$<TARGET_FILE:${abi_hostile_fixture_target}>")
endforeach()
add_dependencies(HoroPackageLifecycleTests HoroExtensionAbiHostileFixture6)
target_compile_definitions(HoroPackageLifecycleTests PRIVATE
    HORO_TEST_GAME_MODULE_PATH="$<TARGET_FILE:HoroPackageGameModule>"
    HORO_TEST_GAME_MODULE_REVISION_PATH="${HORO_PACKAGE_GAME_MODULE_REVISION_FILE}"
    HORO_PACKAGE_TEARDOWN_FAILING_FIXTURE="$<TARGET_FILE:HoroExtensionAbiHostileFixture6>")
add_test(NAME HoroExtensionAbiConformanceCliSupported
    COMMAND "$<TARGET_FILE:horo-extension-conformance>" --json "$<TARGET_FILE:HoroExtensionAbiFixture1>")
set_tests_properties(HoroExtensionAbiConformanceCliSupported PROPERTIES
    LABELS "extensions;sdk;cli"
    PASS_REGULAR_EXPRESSION
        "\"passed\":true,\"code\":\"extension.abi.conformance.passed\"")
add_test(NAME HoroExtensionAbiConformanceCliIncompatible
    COMMAND "${CMAKE_COMMAND}"
        "-DCONFORMANCE=$<TARGET_FILE:horo-extension-conformance>"
        "-DMODULE=$<TARGET_FILE:HoroExtensionAbiFixture2>"
        -P "${PROJECT_SOURCE_DIR}/tests/cmake/VerifyExtensionAbiConformanceFailure.cmake")
set_tests_properties(HoroExtensionAbiConformanceCliIncompatible PROPERTIES
    LABELS "extensions;sdk;cli")
add_test(NAME HoroExtensionAbiConformanceCliRequiresModule
    COMMAND "$<TARGET_FILE:horo-extension-conformance>")
set_tests_properties(HoroExtensionAbiConformanceCliRequiresModule PROPERTIES
    LABELS "extensions;sdk;cli"
    WILL_FAIL TRUE)
target_include_directories(HoroExtensionManagerTests PRIVATE ${PROJECT_SOURCE_DIR}/src/extensions/host)
target_include_directories(HoroExtensionManagerTests PRIVATE ${PROJECT_SOURCE_DIR}/src/extensions/capabilities/asset_pipeline_points)
target_include_directories(HoroExtensionManagerTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_compile_features(HoroExtensionManagerTests PRIVATE cxx_std_20)
target_link_libraries(HoroExtensionManagerTests PRIVATE HoroEngine::Extensions Catch2::Catch2WithMain)
if(TARGET HoroAssetImporterBasicExample)
    add_dependencies(HoroExtensionManagerTests HoroAssetImporterBasicExample)
    target_compile_definitions(HoroExtensionManagerTests PRIVATE
            HORO_BASIC_EXTENSION_DIR="$<TARGET_FILE_DIR:HoroAssetImporterBasicExample>"
    )
endif()
add_test(NAME HoroExtensionManagerTests COMMAND HoroExtensionManagerTests)
if(NOT MSVC OR CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo|MinSizeRel)$")
    foreach(extension_allocation_case IN ITEMS
            "Every recovery admission allocation failure precedes native callbacks and preserves independent status"
            "Completed manifest DOM retirement preserves every allocation failure on valid and rejected schemas")
        add_test(NAME "HoroExtensionManagerAllocationTests::${extension_allocation_case}"
                COMMAND HoroExtensionManagerTests "${extension_allocation_case}")
        set_tests_properties("HoroExtensionManagerAllocationTests::${extension_allocation_case}"
                PROPERTIES LABELS "unit;extensions;allocation" TIMEOUT 90)
    endforeach()
endif()

add_executable(HoroProcessObserverTests unit/extensions/ProcessObserverRegistryTests.cpp)
target_compile_features(HoroProcessObserverTests PRIVATE cxx_std_20)
target_link_libraries(HoroProcessObserverTests PRIVATE HoroEngine::Extensions Catch2::Catch2WithMain)
add_test(NAME HoroProcessObserverTests COMMAND HoroProcessObserverTests)
set_tests_properties(HoroProcessObserverTests PROPERTIES LABELS "unit;extensions;headless")

add_executable(HoroEditorThemeTokenTests
        unit/extensions/EditorThemeTokenTests.cpp
)
target_compile_features(HoroEditorThemeTokenTests PRIVATE cxx_std_20)
target_link_libraries(HoroEditorThemeTokenTests PRIVATE HoroEngine::Extensions Catch2::Catch2WithMain)
add_test(NAME HoroEditorThemeTokenTests COMMAND HoroEditorThemeTokenTests)

add_executable(HoroProjectValidatorRegistryTests
        unit/extensions/ProjectValidatorRegistryTests.cpp
)
target_compile_features(HoroProjectValidatorRegistryTests PRIVATE cxx_std_20)
target_link_libraries(HoroProjectValidatorRegistryTests PRIVATE HoroEngine::Extensions Catch2::Catch2WithMain)
add_test(NAME HoroProjectValidatorRegistryTests COMMAND HoroProjectValidatorRegistryTests)

add_executable(HoroPipelineStepRegistryTests
        unit/extensions/PipelineStepRegistryTests.cpp
)
target_compile_features(HoroPipelineStepRegistryTests PRIVATE cxx_std_20)
target_link_libraries(HoroPipelineStepRegistryTests PRIVATE HoroEngine::Extensions Catch2::Catch2WithMain)
add_test(NAME HoroPipelineStepRegistryTests COMMAND HoroPipelineStepRegistryTests)

add_executable(HoroAssetCookerRegistryTests
        unit/extensions/AssetCookerRegistryTests.cpp
)
target_compile_features(HoroAssetCookerRegistryTests PRIVATE cxx_std_20)
target_link_libraries(HoroAssetCookerRegistryTests PRIVATE HoroEngine::Extensions Catch2::Catch2WithMain)
add_test(NAME HoroAssetCookerRegistryTests COMMAND HoroAssetCookerRegistryTests)

add_library(HoroBackendServiceReference STATIC
        fixtures/extensions/BackendServiceReference.cpp
)
target_compile_features(HoroBackendServiceReference PUBLIC cxx_std_20)
target_include_directories(HoroBackendServiceReference PUBLIC ${PROJECT_SOURCE_DIR}/tests/fixtures/extensions)
target_link_libraries(HoroBackendServiceReference PUBLIC HoroEngine::Extensions)

add_executable(HoroBackendServiceRegistryTests
        unit/extensions/BackendServiceRegistryTests.cpp
)
target_compile_features(HoroBackendServiceRegistryTests PRIVATE cxx_std_20)
target_link_libraries(HoroBackendServiceRegistryTests PRIVATE HoroBackendServiceReference Catch2::Catch2WithMain)
add_test(NAME HoroBackendServiceRegistryTests COMMAND HoroBackendServiceRegistryTests)

add_executable(HoroPlatformProviderAdmissionTests
        fixtures/extensions/PlatformProviderOperationsFixture.c
        unit/platform_services/PlatformProviderAdmissionTests.cpp
        unit/platform_services/PlatformProviderSessionLifecycleTests.cpp
        unit/platform_services/PlatformProviderLifecycleTests.cpp)
target_compile_features(HoroPlatformProviderAdmissionTests PRIVATE cxx_std_20 c_std_11)
set_target_properties(HoroPlatformProviderAdmissionTests PROPERTIES C_EXTENSIONS OFF)
if (MSVC AND CMAKE_C_COMPILER_ID STREQUAL "MSVC")
    target_compile_options(HoroPlatformProviderAdmissionTests PRIVATE "$<$<COMPILE_LANGUAGE:C>:/experimental:c11atomics>")
endif ()
target_include_directories(HoroPlatformProviderAdmissionTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroPlatformProviderAdmissionTests PRIVATE HoroEngine::PlatformServicesExtension Catch2::Catch2WithMain Threads::Threads)
add_dependencies(HoroPlatformProviderAdmissionTests HoroExtensionAbiFixture10 HoroExtensionAbiFixture11)
target_compile_definitions(HoroPlatformProviderAdmissionTests PRIVATE
        HORO_PLATFORM_PROVIDER_FIXTURE="$<TARGET_FILE:HoroExtensionAbiFixture10>"
        HORO_PLATFORM_PROVIDER_OPERATIONS_FIXTURE="$<TARGET_FILE:HoroExtensionAbiFixture11>")
add_test(NAME HoroPlatformProviderAdmissionTests COMMAND HoroPlatformProviderAdmissionTests)

add_library(HoroPlatformPackageFixture MODULE fixtures/extensions/PlatformPackageFixture.c)
target_compile_features(HoroPlatformPackageFixture PRIVATE c_std_11)
set_target_properties(HoroPlatformPackageFixture PROPERTIES C_EXTENSIONS OFF)
target_link_libraries(HoroPlatformPackageFixture PRIVATE HoroEngine::Extensions)

add_executable(HoroPlatformProviderPackageTests unit/packages/PackagePlatformProviderLifecycleTests.cpp)
target_compile_features(HoroPlatformProviderPackageTests PRIVATE cxx_std_20)
target_include_directories(HoroPlatformProviderPackageTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support ${PROJECT_SOURCE_DIR}/tests/helpers)
target_link_libraries(HoroPlatformProviderPackageTests PRIVATE HoroEngine::PackageLifecycle HoroEngine::PlatformServicesExtension
    HoroEngine::Platform nlohmann_json::nlohmann_json miniz Catch2::Catch2WithMain)
add_dependencies(HoroPlatformProviderPackageTests HoroPlatformPackageFixture HoroExtensionAbiFixture0 HoroExtensionAbiFixture4)
target_compile_definitions(HoroPlatformProviderPackageTests PRIVATE
    HORO_PACKAGE_PROVIDER_FIXTURE="$<TARGET_FILE:HoroPlatformPackageFixture>"
    HORO_PACKAGE_NATIVE_FIXTURE="$<TARGET_FILE:HoroExtensionAbiFixture4>"
    HORO_PACKAGE_EMPTY_FIXTURE="$<TARGET_FILE:HoroExtensionAbiFixture0>")
horo_register_catch_test(HoroPlatformProviderPackageTests LABELS "packages;platform-services;extensions;headless")

add_executable(HoroBackendOperationRegistryTests
        unit/extensions/BackendOperationRegistryTests.cpp
)
target_compile_features(HoroBackendOperationRegistryTests PRIVATE cxx_std_20)
target_link_libraries(HoroBackendOperationRegistryTests PRIVATE HoroEngine::Extensions Catch2::Catch2WithMain)
add_test(NAME HoroBackendOperationRegistryTests COMMAND HoroBackendOperationRegistryTests)

add_executable(HoroScriptInvocationTests
        unit/extensions/ScriptValueTests.cpp
        unit/extensions/ScriptInvocationTests.cpp
        unit/extensions/ScriptCapabilityContextTests.cpp
)
target_compile_features(HoroScriptInvocationTests PRIVATE cxx_std_20)
target_link_libraries(HoroScriptInvocationTests PRIVATE HoroEngine::Extensions Catch2::Catch2WithMain)
add_test(NAME HoroScriptInvocationTests COMMAND HoroScriptInvocationTests)

add_test(
        NAME HoroBackendServiceRegistryUnresponsiveRetirementTests
        COMMAND HoroBackendServiceRegistryTests
                "Backend service retains an unresponsive provider and requires restart after its drain deadline")
add_test(
        NAME HoroBackendServiceRegistryConcurrentRetirementTests
        COMMAND HoroBackendServiceRegistryTests
                "Backend service finalization is not complete before Shutdown returns")

add_executable(HoroToolchainProviderRegistryTests
        unit/extensions/ToolchainProviderRegistryTests.cpp
)
target_compile_features(HoroToolchainProviderRegistryTests PRIVATE cxx_std_20)
target_link_libraries(HoroToolchainProviderRegistryTests PRIVATE HoroEngine::Extensions Catch2::Catch2WithMain)
add_test(NAME HoroToolchainProviderRegistryTests COMMAND HoroToolchainProviderRegistryTests)

add_executable(HoroSecurityBaselineTests unit/security/SecurityBaselineTests.cpp)
target_compile_features(HoroSecurityBaselineTests PRIVATE cxx_std_20)
target_link_libraries(HoroSecurityBaselineTests PRIVATE
        HoroEngine::Security HoroEngine::Platform Catch2::Catch2WithMain MbedTLS::mbedcrypto)
add_test(NAME HoroSecurityBaselineTests COMMAND HoroSecurityBaselineTests)

add_executable(HoroAgentPolicyTests unit/security/AgentPolicyTests.cpp)
target_compile_features(HoroAgentPolicyTests PRIVATE cxx_std_20)
target_link_libraries(HoroAgentPolicyTests PRIVATE HoroEngine::Security Catch2::Catch2WithMain)
horo_register_catch_test(HoroAgentPolicyTests LABELS "unit;security;headless")

if (HORO_BUILD_RENDER_OPENGL)
    add_executable(HoroOpenGLHostAdmissionInternalConsumer support/OpenGLHostAdmissionInternalConsumer.cpp)
    target_link_libraries(HoroOpenGLHostAdmissionInternalConsumer PRIVATE HoroOpenGLHostAdmissionInternal)
    add_test(NAME HoroOpenGLHostAdmissionInternalConsumer COMMAND HoroOpenGLHostAdmissionInternalConsumer)
    set_tests_properties(HoroOpenGLHostAdmissionInternalConsumer PROPERTIES LABELS "unit;headless;sonar-coverage")
    add_executable(HoroRenderOpenGLTests
            support/AllocationProbe.cpp
            unit/runtime/renderer/OpenGLRenderBackendTests.cpp
            unit/runtime/renderer/OpenGLCommandAdaptationTests.cpp
            unit/runtime/renderer/OpenGLShaderRealizationTests.cpp
            unit/runtime/renderer/OpenGLSamplerRealizationTests.cpp
            unit/runtime/renderer/OpenGLMaterialBindingTests.cpp
            unit/runtime/renderer/OpenGLRenderBackendQualificationTests.cpp
            unit/runtime/renderer/OpenGLRenderResourceTests.cpp
            unit/runtime/renderer/OpenGLRenderGraphTests.cpp
    )

    target_compile_features(HoroRenderOpenGLTests PRIVATE cxx_std_20)
    target_include_directories(HoroRenderOpenGLTests PRIVATE
            ${PROJECT_SOURCE_DIR}/src/runtime/renderer/modules/opengl
            ${PROJECT_SOURCE_DIR}/src/runtime/renderer/frontend
            ${PROJECT_SOURCE_DIR}/tests/support
    )
    target_link_libraries(HoroRenderOpenGLTests
            PRIVATE
            HoroEngine::RenderFrontend
            HoroEngine::RenderOpenGL
            HoroOpenGLHostAdmissionInternal
            HoroEngine::VfxApi
    )
    if (HORO_ENABLE_GPU_SMOKE_TESTS)
        add_executable(HoroOpenGLSurfaceLifecycleSmoke integration/renderer/OpenGLSurfaceLifecycleSmoke.cpp)
        target_compile_features(HoroOpenGLSurfaceLifecycleSmoke PRIVATE cxx_std_20)
        target_link_libraries(HoroOpenGLSurfaceLifecycleSmoke PRIVATE Catch2::Catch2WithMain
                HoroEditorPresentationSurfaceInternal HoroSdlOpenGLPresentationInternal HoroEngine::RenderFrontend
                HoroEngine::RenderOpenGL HoroThirdParty::Glad HoroOpenGLHostAdmissionInternal)
        horo_register_catch_test(HoroOpenGLSurfaceLifecycleSmoke LABELS "gpu;display;opengl;surface")
        add_executable(HoroOpenGLMaterialSmoke integration/renderer/OpenGLMaterialSmoke.cpp)
        target_sources(HoroOpenGLMaterialSmoke PRIVATE integration/renderer/OpenGLVfxSmoke.cpp support/LockedVfxShaderFixture.cpp)
        target_compile_definitions(HoroOpenGLMaterialSmoke PRIVATE
                HORO_VFX_LOCKED_FIXTURE_DIRECTORY="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/shaders/vfx_locked")
        target_compile_features(HoroOpenGLMaterialSmoke PRIVATE cxx_std_20)
        target_include_directories(HoroOpenGLMaterialSmoke PRIVATE
                ${PROJECT_SOURCE_DIR}/src/runtime/renderer/modules/opengl
                ${PROJECT_SOURCE_DIR}/src/runtime/renderer/frontend
                ${PROJECT_SOURCE_DIR}/tests/support
                ${PROJECT_SOURCE_DIR}/tests/unit/runtime/renderer)
        target_link_libraries(HoroOpenGLMaterialSmoke PRIVATE Catch2::Catch2WithMain
                HoroEngine::RenderFrontend HoroEngine::RenderOpenGL HoroThirdParty::Glad ${HORO_SDL3_TARGET}
                HoroOpenGLHostAdmissionInternal HoroShaderReflectionCookInternal HoroEngine::VfxApi)
        # Xvfb coverage executes the same pixel/state contract, not hardware qualification.
        # The original native case remains registered for opt-in device qualification.
        catch_discover_tests(HoroOpenGLMaterialSmoke
                TEST_PREFIX "HoroOpenGLMaterialSmoke::"
                TEST_SPEC "[hardware-qualification]"
                TEST_LIST HoroOpenGLMaterialHardwareTests)
        catch_discover_tests(HoroOpenGLMaterialSmoke
                TEST_PREFIX "HoroOpenGLMaterialSmoke::"
                TEST_SPEC "[software-coverage]"
                TEST_LIST HoroOpenGLMaterialCoverageTests)
        set(material_properties_file "${CMAKE_CURRENT_BINARY_DIR}/HoroOpenGLMaterialSmoke_evidence_properties.cmake")
        file(GENERATE OUTPUT "${material_properties_file}" CONTENT
                "if(HoroOpenGLMaterialHardwareTests)\n    set_tests_properties(\${HoroOpenGLMaterialHardwareTests} PROPERTIES LABELS [==[gpu;display;opengl;material;hardware-qualification]==] TIMEOUT 60 RUN_SERIAL TRUE)\nendif()\nif(HoroOpenGLMaterialCoverageTests)\n    set_tests_properties(\${HoroOpenGLMaterialCoverageTests} PROPERTIES LABELS [==[display;opengl;material;software-coverage;sonar-coverage]==] TIMEOUT 60 RUN_SERIAL TRUE)\nendif()\n")
        set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${material_properties_file}")
    endif ()
    if (HORO_BUILD_EDITOR_GUI)
        add_executable(HoroEditorViewportOpenGLSmoke
                integration/renderer/EditorViewportOpenGLSmoke.cpp
        )

        target_compile_features(HoroEditorViewportOpenGLSmoke PRIVATE cxx_std_20)
        target_compile_definitions(HoroEditorViewportOpenGLSmoke PRIVATE GL_SILENCE_DEPRECATION)
        target_include_directories(HoroEditorViewportOpenGLSmoke PRIVATE ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/tests/support)
        target_link_libraries(HoroEditorViewportOpenGLSmoke
                PRIVATE
                Catch2::Catch2WithMain
                HoroEngine::CinematicCameraRuntime
                HoroEngine::EditorViewportOpenGL
                HoroEngine::RenderFrontend
                HoroThirdParty::Glad
                HoroThirdParty::ImGuiOpenGL
        )

        if (HORO_ENABLE_GPU_SMOKE_TESTS)
            if (TARGET HoroEditor)
                set(HORO_OPENGL_FIRST_FRAME_HOME "${CMAKE_CURRENT_BINARY_DIR}/first-frame-home/opengl")
                file(MAKE_DIRECTORY "${HORO_OPENGL_FIRST_FRAME_HOME}")
                add_test(NAME HoroEditorOpenGLFirstFrame
                        COMMAND $<TARGET_FILE:HoroEditor> --renderer opengl --exit-after-first-frame)
                set_tests_properties(HoroEditorOpenGLFirstFrame PROPERTIES
                        LABELS "gpu;display;editor"
                        ENVIRONMENT "HOME=${HORO_OPENGL_FIRST_FRAME_HOME};USERPROFILE=${HORO_OPENGL_FIRST_FRAME_HOME}"
                )
                set(HORO_OPENGL_SURFACE_HOME "${CMAKE_CURRENT_BINARY_DIR}/surface-lifecycle-home/opengl")
                file(MAKE_DIRECTORY "${HORO_OPENGL_SURFACE_HOME}")
                add_test(NAME HoroEditorOpenGLSurfaceRecovery
                        COMMAND $<TARGET_FILE:HoroEditor> --renderer opengl --exit-after-frames 32
                                --qualify-opengl-surface-lifecycle)
                set_tests_properties(HoroEditorOpenGLSurfaceRecovery PROPERTIES
                        LABELS "gpu;display;editor;opengl;surface"
                        TIMEOUT 60
                        PASS_REGULAR_EXPRESSION "HoroEditor surface lifecycle qualification passed"
                        ENVIRONMENT "HOME=${HORO_OPENGL_SURFACE_HOME};USERPROFILE=${HORO_OPENGL_SURFACE_HOME}"
                )
                # Software coverage runs the real application and observer, not
                # the material fixture. Native qualification entries stay distinct.
                set(HORO_OPENGL_COVERAGE_HOME "${CMAKE_CURRENT_BINARY_DIR}/software-coverage-home/opengl")
                file(MAKE_DIRECTORY "${HORO_OPENGL_COVERAGE_HOME}/first-frame"
                        "${HORO_OPENGL_COVERAGE_HOME}/surface-lifecycle")
                add_test(NAME HoroEditorOpenGLFirstFrameSoftwareCoverage
                        COMMAND $<TARGET_FILE:HoroEditor> --renderer opengl --exit-after-first-frame)
                set_tests_properties(HoroEditorOpenGLFirstFrameSoftwareCoverage PROPERTIES
                        LABELS "display;editor;opengl;software-coverage;sonar-coverage"
                        TIMEOUT 60
                        RUN_SERIAL TRUE
                        ENVIRONMENT "HOME=${HORO_OPENGL_COVERAGE_HOME}/first-frame;USERPROFILE=${HORO_OPENGL_COVERAGE_HOME}/first-frame"
                )
                add_test(NAME HoroEditorOpenGLSurfaceRecoverySoftwareCoverage
                        COMMAND $<TARGET_FILE:HoroEditor> --renderer opengl --exit-after-frames 32
                                --qualify-opengl-surface-lifecycle)
                set_tests_properties(HoroEditorOpenGLSurfaceRecoverySoftwareCoverage PROPERTIES
                        LABELS "display;editor;opengl;surface;software-coverage;sonar-coverage"
                        TIMEOUT 60
                        RUN_SERIAL TRUE
                        PASS_REGULAR_EXPRESSION "HoroEditor surface lifecycle qualification passed"
                        ENVIRONMENT "HOME=${HORO_OPENGL_COVERAGE_HOME}/surface-lifecycle;USERPROFILE=${HORO_OPENGL_COVERAGE_HOME}/surface-lifecycle"
                )
            endif ()
        endif ()
    endif ()
endif ()

if (NOT HORO_BUILD_RENDER_METAL)
    add_executable(HoroMetalDeviceCapabilityTests
            unit/runtime/renderer/MetalPresentationFeedbackTests.cpp
            unit/runtime/renderer/MetalParallelWorkTests.cpp
            unit/runtime/renderer/MetalParallelLeaseTests.cpp
            unit/runtime/renderer/MetalRecordingActivityTests.cpp
            unit/runtime/renderer/MetalCommandExecutionTests.cpp
            unit/runtime/renderer/MetalDeviceCapabilityTests.cpp
            unit/runtime/renderer/MetalRenderBackendTests.cpp
            unit/runtime/renderer/MetalRenderBackendQualificationTests.cpp
            unit/runtime/renderer/MetalResourcePolicyTests.cpp
            ${PROJECT_SOURCE_DIR}/src/runtime/renderer/modules/metal/MetalDeviceCapabilities.cpp
            ${PROJECT_SOURCE_DIR}/src/runtime/renderer/modules/metal/MetalCommandExecution.cpp
            ${PROJECT_SOURCE_DIR}/src/runtime/renderer/modules/metal/MetalRenderBackend.cpp
            ${PROJECT_SOURCE_DIR}/src/runtime/renderer/modules/metal/MetalRenderBackendErrors.cpp
            ${PROJECT_SOURCE_DIR}/src/runtime/renderer/modules/metal/MetalResourcePolicy.cpp
    )
    target_compile_features(HoroMetalDeviceCapabilityTests PRIVATE cxx_std_20)
    target_include_directories(HoroMetalDeviceCapabilityTests PRIVATE
            ${PROJECT_SOURCE_DIR}/src
            ${PROJECT_SOURCE_DIR}/tests/support
    )
    target_link_libraries(HoroMetalDeviceCapabilityTests PRIVATE
            Catch2::Catch2WithMain
            HoroEngine::RenderFrontend
    )
    horo_register_catch_test(HoroMetalDeviceCapabilityTests LABELS "native;renderer;metal;capabilities")
endif ()

if (HORO_BUILD_RENDER_METAL)
    add_executable(HoroMetalGraphExecutionSmoke integration/renderer/MetalGraphExecutionSmoke.mm)
    target_sources(HoroMetalGraphExecutionSmoke PRIVATE integration/renderer/MetalParallelRecordingSmoke.mm)
    target_sources(HoroMetalGraphExecutionSmoke PRIVATE integration/renderer/MetalLightFrameUploadSmoke.mm)
    target_sources(HoroMetalGraphExecutionSmoke PRIVATE integration/renderer/MetalLightCullingSmoke.mm)
    target_sources(HoroMetalGraphExecutionSmoke PRIVATE integration/renderer/MetalVfxGpuSubmissionSmoke.mm)
    target_sources(HoroMetalGraphExecutionSmoke PRIVATE integration/renderer/MetalUiPaintSmoke.mm
        integration/renderer/MetalUiPaintFixture.cpp)
    target_compile_features(HoroMetalGraphExecutionSmoke PRIVATE cxx_std_20)
    target_compile_options(HoroMetalGraphExecutionSmoke PRIVATE -fobjc-arc)
    target_include_directories(HoroMetalGraphExecutionSmoke PRIVATE ${PROJECT_SOURCE_DIR}/src
            ${PROJECT_SOURCE_DIR}/tests/unit/runtime/renderer)
    target_link_libraries(HoroMetalGraphExecutionSmoke PRIVATE Catch2::Catch2WithMain HoroEngine::RenderMetal HoroShaderReflectionCookInternal "-framework Metal")
    if (HORO_ENABLE_GPU_SMOKE_TESTS)
        horo_register_catch_test(HoroMetalGraphExecutionSmoke
            LABELS "gpu;metal;renderer" PROPERTIES SKIP_RETURN_CODE 4)
    endif ()
    if (HORO_ENABLE_GPU_SMOKE_TESTS)
        find_program(HORO_METAL_FIXTURE_XCRUN xcrun REQUIRED)
        set(metal_preparation_fixture "${CMAKE_CURRENT_BINARY_DIR}/MetalPreparationFixture.metallib")
        # These fixture tools consume no engine-produced files. Avoid inheriting executable archive dependencies
        # so their Apple-only tool environment cannot accidentally rebuild engine C/C++ with another developer profile.
        set(metal_fixture_dependency_options)
        if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.27")
            list(APPEND metal_fixture_dependency_options DEPENDS_EXPLICIT_ONLY)
        endif()
        add_custom_command(OUTPUT "${metal_preparation_fixture}"
                COMMAND "${HORO_METAL_FIXTURE_XCRUN}" -sdk macosx metal -std=macos-metal2.4 -mmacosx-version-min=14.0
                        -c "${CMAKE_CURRENT_SOURCE_DIR}/integration/renderer/MetalPreparationFixture.metal"
                        -o "${CMAKE_CURRENT_BINARY_DIR}/MetalPreparationFixture.air"
                COMMAND "${HORO_METAL_FIXTURE_XCRUN}" -sdk macosx metallib "${CMAKE_CURRENT_BINARY_DIR}/MetalPreparationFixture.air"
                        -o "${metal_preparation_fixture}"
                DEPENDS integration/renderer/MetalPreparationFixture.metal ${metal_fixture_dependency_options} VERBATIM)
        add_executable(HoroMetalShaderPreparationSmoke integration/renderer/MetalShaderPreparationSmoke.mm "${metal_preparation_fixture}")
        # Compile the authentic locked translations through the existing native-fixture authority.
        # Separate libraries preserve independent stage structs and ordinary/masked entry-point identities.
        set(vfx_metal_fixtures)
        foreach(vfx_stage IN ITEMS vs ps masked-ps)
            set(vfx_library "${CMAKE_CURRENT_BINARY_DIR}/VfxLocked-${vfx_stage}.metallib")
            add_custom_command(OUTPUT "${vfx_library}"
                    COMMAND "${HORO_METAL_FIXTURE_XCRUN}" -sdk macosx metal -std=macos-metal2.4 -mmacosx-version-min=14.0
                            -c "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/shaders/vfx_locked/${vfx_stage}.metal"
                            -o "${CMAKE_CURRENT_BINARY_DIR}/VfxLocked-${vfx_stage}.air"
                    COMMAND "${HORO_METAL_FIXTURE_XCRUN}" -sdk macosx metallib
                            "${CMAKE_CURRENT_BINARY_DIR}/VfxLocked-${vfx_stage}.air" -o "${vfx_library}"
                    DEPENDS "fixtures/shaders/vfx_locked/${vfx_stage}.metal" ${metal_fixture_dependency_options} VERBATIM)
            # Portable native tests admit these six exact captured inputs alongside the three real libraries.
            foreach (vfx_suffix IN ITEMS metal reflection.json)
                configure_file("${CMAKE_CURRENT_SOURCE_DIR}/fixtures/shaders/vfx_locked/${vfx_stage}.${vfx_suffix}"
                        "${CMAKE_CURRENT_BINARY_DIR}/vfx_locked/${vfx_stage}.${vfx_suffix}" COPYONLY)
            endforeach ()
            list(APPEND vfx_metal_fixtures "${vfx_library}")
        endforeach()
        target_sources(HoroMetalShaderPreparationSmoke PRIVATE integration/renderer/MetalVfxPreparationSmoke.mm
                support/LockedVfxShaderFixture.cpp ${vfx_metal_fixtures})
        target_compile_features(HoroMetalShaderPreparationSmoke PRIVATE cxx_std_20)
        target_compile_options(HoroMetalShaderPreparationSmoke PRIVATE -fobjc-arc)
        target_compile_definitions(HoroMetalShaderPreparationSmoke PRIVATE HORO_METAL_PREPARATION_FIXTURE="MetalPreparationFixture.metallib")
        target_compile_definitions(HoroMetalShaderPreparationSmoke PRIVATE HORO_VFX_METAL_FIXTURE_DIRECTORY="."
                HORO_VFX_LOCKED_FIXTURE_DIRECTORY="vfx_locked")
        target_include_directories(HoroMetalShaderPreparationSmoke PRIVATE ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/tests/support)
        target_link_libraries(HoroMetalShaderPreparationSmoke PRIVATE Catch2::Catch2WithMain HoroEngine::RenderMetal HoroShaderReflectionCookInternal "-framework Metal")
        add_test(NAME HoroMetalShaderPreparationSmoke COMMAND HoroMetalShaderPreparationSmoke)
        set_tests_properties(HoroMetalShaderPreparationSmoke PROPERTIES LABELS "gpu;metal;shader;material" TIMEOUT 60 RUN_SERIAL TRUE SKIP_RETURN_CODE 4
                WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
    endif ()
    add_executable(HoroRenderMetalTests
            support/AllocationProbe.cpp
            unit/runtime/renderer/MetalDrawableAcquisitionTests.mm
            unit/runtime/renderer/MetalPresentationFeedbackTests.cpp
            unit/runtime/renderer/MetalParallelWorkTests.cpp
            unit/runtime/renderer/MetalParallelLeaseTests.cpp
            unit/runtime/renderer/MetalRecordingActivityTests.cpp
            unit/runtime/renderer/MetalParallelCompletionTests.mm
            unit/runtime/renderer/MetalCommandExecutionTests.cpp
            unit/runtime/renderer/MetalDeviceCapabilityTests.cpp
            unit/runtime/renderer/MetalRenderBackendTests.cpp
            unit/runtime/renderer/MetalRenderBackendQualificationTests.cpp
            unit/runtime/renderer/MetalResourceFormatsTests.mm
            unit/runtime/renderer/MetalResourcePolicyTests.cpp
    )

    target_compile_features(HoroRenderMetalTests PRIVATE cxx_std_20)
    # These .mm files use the CXX driver but share ARC-owned types with production.
    set_source_files_properties(
            unit/runtime/renderer/MetalDrawableAcquisitionTests.mm
            unit/runtime/renderer/MetalParallelCompletionTests.mm
            unit/runtime/renderer/MetalResourceFormatsTests.mm
            PROPERTIES COMPILE_OPTIONS "-fobjc-arc"
    )
    target_include_directories(HoroRenderMetalTests PRIVATE
            ${PROJECT_SOURCE_DIR}/src
            ${PROJECT_SOURCE_DIR}/tests/support
    )
    target_link_libraries(HoroRenderMetalTests
            PRIVATE
            HoroEngine::RenderFrontend
            HoroEngine::RenderMetal
    )
    if (HORO_BUILD_EDITOR_GUI)
        add_executable(HoroEditorViewportMetalSmoke
                integration/renderer/EditorViewportMetalSmoke.mm
                integration/renderer/MetalPresentationSmoke.mm
        )

        target_compile_features(HoroEditorViewportMetalSmoke PRIVATE cxx_std_20)
        target_compile_options(HoroEditorViewportMetalSmoke PRIVATE -fobjc-arc)
        target_include_directories(HoroEditorViewportMetalSmoke PRIVATE ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/tests/support)
        target_link_libraries(HoroEditorViewportMetalSmoke
                PRIVATE
                Catch2::Catch2WithMain
                HoroEngine::EditorViewportMetal
                HoroEngine::RenderFrontend
                HoroEngine::RenderMetal
                HoroThirdParty::ImGuiMetal
                ${HORO_SDL3_TARGET}
                "-framework Metal"
                "-framework QuartzCore"
        )

        add_executable(HoroMetalUploadShutdownSmoke
                integration/renderer/MetalUploadShutdownSmoke.mm
        )
        target_compile_features(HoroMetalUploadShutdownSmoke PRIVATE cxx_std_20)
        target_include_directories(HoroMetalUploadShutdownSmoke PRIVATE ${PROJECT_SOURCE_DIR}/src)
        target_link_libraries(HoroMetalUploadShutdownSmoke
                PRIVATE
                Catch2::Catch2WithMain
                HoroEngine::EditorViewportMetal
                HoroEngine::RenderFrontend
                HoroEngine::RenderMetal
                ${HORO_SDL3_TARGET}
                "-framework Metal"
                "-framework QuartzCore"
        )

        if (HORO_ENABLE_GPU_SMOKE_TESTS)
            if (TARGET HoroEditor)
                set(HORO_METAL_FIRST_FRAME_HOME "${CMAKE_CURRENT_BINARY_DIR}/first-frame-home/metal")
                file(MAKE_DIRECTORY "${HORO_METAL_FIRST_FRAME_HOME}")
                add_test(NAME HoroEditorMetalFirstFrame
                        COMMAND $<TARGET_FILE:HoroEditor> --renderer metal --exit-after-first-frame)
                set_tests_properties(HoroEditorMetalFirstFrame PROPERTIES
                        LABELS "gpu;display;metal;editor"
                        ENVIRONMENT "HOME=${HORO_METAL_FIRST_FRAME_HOME};USERPROFILE=${HORO_METAL_FIRST_FRAME_HOME}"
                        FAIL_REGULAR_EXPRESSION "Runtime frame failed"
                )
            endif ()
        endif ()
    endif ()
endif ()

add_executable(HoroD3D12InitializationTests
        unit/runtime/renderer/D3D12InitializationTests.cpp
)
target_compile_features(HoroD3D12InitializationTests PRIVATE cxx_std_20)
target_link_libraries(HoroD3D12InitializationTests PRIVATE
        Catch2::Catch2WithMain HoroRenderD3D12TestingInternal)
horo_register_catch_test(HoroD3D12InitializationTests LABELS "native;renderer;d3d12;qualification")

if (HORO_BUILD_RENDER_VULKAN)
    add_executable(HoroRenderVulkanTests
        unit/runtime/renderer/VulkanHostGraphicsRequirementsTests.cpp
        unit/runtime/renderer/VulkanPresentationRuntimeTests.cpp
        unit/runtime/renderer/VulkanPresentationBackendTests.cpp
            unit/runtime/renderer/VulkanRenderBackendTests.cpp
            unit/runtime/renderer/VulkanResourceRuntimeTests.cpp
            unit/runtime/renderer/VulkanShaderRuntimeTests.cpp
            unit/runtime/renderer/VulkanCommandRuntimeTests.cpp
            unit/runtime/renderer/VulkanGraphRuntimeTests.cpp
            unit/runtime/renderer/VulkanTextureUploadTests.cpp
            unit/runtime/renderer/VulkanGuiCommandTests.cpp
            unit/runtime/renderer/VulkanExternalImageTests.cpp
    )
    target_compile_features(HoroRenderVulkanTests PRIVATE cxx_std_20)
    if (MSVC)
        # The integration fixtures retain bounded by-value XR snapshots and their Result temporaries.
        # Reserve bounded headroom for these snapshots without altering runtime product targets.
        target_link_options(HoroRenderVulkanTests PRIVATE "/STACK:8388608")
    endif ()
    target_include_directories(HoroRenderVulkanTests PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}
            ${PROJECT_SOURCE_DIR}/src
            ${PROJECT_SOURCE_DIR}/tests/support
    )
    target_link_libraries(HoroRenderVulkanTests PRIVATE
            Catch2::Catch2WithMain
            HoroRenderFrontendResourceAccessInternal
            HoroRenderVulkanHostInterface
            HoroEngine::RenderFrontend
            HoroEngine::RenderVulkan
            HoroRenderVulkanExternalImagesInterface
            HoroEditorVulkanShaderInternal
            ${CMAKE_DL_LIBS}
            Vulkan::Headers
    )
    if (HORO_BUILD_XR_OPENXR)
        target_sources(HoroRenderVulkanTests PRIVATE unit/runtime/xr/OpenXRVulkanIntegrationTests.cpp
            unit/runtime/xr/OpenXRSelectedVulkanBindingTests.cpp)
        add_library(HoroXROpenXRVulkanHostInterfaceConsumer OBJECT public_headers/OpenXRVulkanSwapchainConsumer.cpp)
        target_link_libraries(HoroXROpenXRVulkanHostInterfaceConsumer PRIVATE HoroXROpenXRVulkanHostInterface)
        add_dependencies(HoroRenderVulkanTests HoroXROpenXRVulkanHostInterfaceConsumer)
        target_link_libraries(HoroRenderVulkanTests PRIVATE HoroXROpenXRVulkanHostInterface HoroXROpenXRVulkan)
    endif ()
    if (TARGET HoroEditorVulkanXrHostInterface)
        target_sources(HoroRenderVulkanTests PRIVATE unit/editor/EditorVulkanXrMirrorTests.cpp)
        target_link_libraries(HoroRenderVulkanTests PRIVATE HoroEditorVulkanXrHostInterface)
    endif ()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID AND TARGET HoroOpenXRApplicationHost)
        # Test-only artifact uses the real signed package/native loader path and the existing executable-owned native script.
        add_library(HoroScriptedOpenXRLoader SHARED fixtures/ScriptedOpenXRLoader.cpp)
        target_compile_features(HoroScriptedOpenXRLoader PRIVATE cxx_std_20)
        target_link_libraries(HoroScriptedOpenXRLoader PRIVATE HoroOpenXRHeaders)
        set_target_properties(HoroScriptedOpenXRLoader PROPERTIES PREFIX "" OUTPUT_NAME "horo-scripted-openxr-loader")
        target_sources(HoroRenderVulkanTests PRIVATE unit/runtime/xr/OpenXRApplicationLifecycleTests.cpp)
        target_include_directories(HoroRenderVulkanTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/src/physics")
        target_link_libraries(HoroRenderVulkanTests PRIVATE HoroOpenXRApplicationHost HoroEngine::XRAnchorSaveIntegration HoroEngine::RenderNull HoroEngine::SceneRenderExtraction
            HoroHostSignatureDocuments HoroEditorVulkanShaderInternal HoroUiPaintShaderPackage nlohmann_json::nlohmann_json MbedTLS::mbedcrypto miniz)
        target_link_libraries(HoroRenderVulkanTests PRIVATE HoroThirdParty::ImGuiVulkan ${HORO_SDL3_TARGET})
        target_compile_definitions(HoroRenderVulkanTests PRIVATE HORO_TEST_OPENXR_LOADER="$<TARGET_FILE:HoroScriptedOpenXRLoader>")
        set_target_properties(HoroRenderVulkanTests PROPERTIES ENABLE_EXPORTS ON)
        add_dependencies(HoroRenderVulkanTests HoroScriptedOpenXRLoader)
        if(TARGET HoroEditorOpenXRBootstrap)
            target_sources(HoroOpenXRProductHostTests PRIVATE unit/runtime/xr/EditorOpenXRInstalledBootstrapTests.cpp)
            target_include_directories(HoroOpenXRProductHostTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
                "${CMAKE_CURRENT_SOURCE_DIR}/support")
            target_link_libraries(HoroOpenXRProductHostTests PRIVATE miniz HoroOpenXRApplicationBindings)
            target_compile_definitions(HoroOpenXRProductHostTests PRIVATE HORO_TEST_OPENXR_LOADER="$<TARGET_FILE:HoroScriptedOpenXRLoader>")
            add_dependencies(HoroOpenXRProductHostTests HoroScriptedOpenXRLoader)
        endif()
    endif()
    horo_register_catch_test(HoroRenderVulkanTests LABELS "native;renderer;vulkan;qualification")
    if (HORO_ENABLE_GPU_SMOKE_TESTS AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
        add_executable(HoroVulkanCommandExecutionSmoke integration/renderer/VulkanCommandExecutionSmoke.cpp)
        target_compile_features(HoroVulkanCommandExecutionSmoke PRIVATE cxx_std_20)
        target_include_directories(HoroVulkanCommandExecutionSmoke PRIVATE
                ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/tests)
        target_compile_definitions(HoroVulkanCommandExecutionSmoke PRIVATE
                HORO_PROJECT_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
                HORO_VFX_GPU_VULKAN_FIXTURE_PATH="${PROJECT_SOURCE_DIR}/tests/fixtures/shaders/vfx_gpu_vulkan_locked")
        target_link_libraries(HoroVulkanCommandExecutionSmoke PRIVATE Catch2::Catch2WithMain
                HoroEngine::RenderFrontend HoroEngine::RenderVulkan HoroRenderVulkanHostInterface HoroRenderFrontendResourceAccessInternal
                HoroEngine::VfxApi HoroVfxGpuVulkanCookInternal HoroEngine::ShaderCompilerToolchain
                HoroEngine::Platform HoroEngine::SceneRenderExtraction Vulkan::Headers ${CMAKE_DL_LIBS})
        add_test(NAME HoroVulkanCommandExecutionSmoke COMMAND HoroVulkanCommandExecutionSmoke)
        set_tests_properties(HoroVulkanCommandExecutionSmoke PROPERTIES
                LABELS "gpu;vulkan;renderer;qualification" TIMEOUT 45 RUN_SERIAL TRUE SKIP_RETURN_CODE 4
                FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")
        add_test(NAME HoroVulkanVfxGpuParity COMMAND HoroVulkanCommandExecutionSmoke "[vfx-parity]")
        set_tests_properties(HoroVulkanVfxGpuParity PROPERTIES
                LABELS "gpu;vulkan;renderer;vfx;qualification" TIMEOUT 90 RUN_SERIAL TRUE SKIP_RETURN_CODE 4
                FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")
        add_test(NAME HoroVulkanVfxGpuBudget COMMAND HoroVulkanCommandExecutionSmoke "[vfx-budget]")
        set_tests_properties(HoroVulkanVfxGpuBudget PROPERTIES
                LABELS "gpu;vulkan;renderer;vfx;qualification;performance" TIMEOUT 120 RUN_SERIAL TRUE SKIP_RETURN_CODE 4
                FAIL_REGULAR_EXPRESSION "Validation Error;VUID-")
    endif ()
endif ()

# Native editor qualification consumes the same host-owned Vulkan GUI/viewport pair.
# Platform admission remains intact; macOS cannot qualify this backend via a guard bypass.
if (HORO_ENABLE_GPU_SMOKE_TESTS AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux") AND TARGET HoroEditorVulkanGuiInternal)
    add_executable(HoroEditorVulkanPresentationSmoke
        integration/renderer/EditorVulkanPresentationSmoke.cpp
        ${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/EditorVulkanShaderAssets.cpp)
    target_include_directories(HoroEditorVulkanPresentationSmoke PRIVATE
        ${PROJECT_SOURCE_DIR}/src ${PROJECT_SOURCE_DIR}/apps/HoroEditor/app ${PROJECT_SOURCE_DIR}/tests/support)
    target_compile_definitions(HoroEditorVulkanPresentationSmoke PRIVATE HORO_ENGINE_VERSION_STRING="${PROJECT_VERSION}")
    target_link_libraries(HoroEditorVulkanPresentationSmoke PRIVATE
        HoroEditorVulkanGuiInternal HoroEngine::RenderVulkan HoroThirdParty::ImGuiVulkan ${HORO_SDL3_TARGET}
        HoroEngine::CinematicCameraRuntime HoroColorOutputPackageInternal HoroEditorImageProviderHostInternal HoroEngine::Platform
        HoroRuntimeUiPaintHost HoroUiPaintShaderPackage)
    horo_register_catch_test(HoroEditorVulkanPresentationSmoke LABELS "native;renderer;vulkan;gui;qualification")
endif ()

set(HORO_CATCH_TEST_TARGETS
        HoroInputTests
        HoroGameplayRuntimeTests
        HoroGameModuleHostTests
        HoroLuaBehaviorTests
        HoroEditorPlaySessionControllerTests
        HoroUpdateExperienceSessionTests
        HoroProjectGameplayRegistryTests
        HoroProjectIntegrityValidatorServiceTests
        HoroSceneMathTests
        HoroFoundationStringTests
        HoroFoundationSha256Tests
        HoroStructuredLogStoreTests
        HoroObservabilityTests
        HoroHostObservabilityTests
        HoroActivityStoreTests
        HoroPrimitiveMeshTests
        HoroEditorWelcomeControllerTests
        HoroEditorModalHostTests
        HoroGuiScreenHostLifecycleTests
        HoroSettingsModalLifecycleTests
        HoroEditorPresentationTests
        HoroAssetImportModalLifecycleTests
        HoroEditorLocalizationServiceTests
        HoroProjectCreationControllerTests
        HoroRendererAvailabilityTests
        HoroProjectMetadataTests
        HoroProjectCompatibilityTests
        HoroReleaseVersionTests
        HoroDistributionModelTests
        HoroReleaseProfileTests
        HoroReleasePreflightTests
        HoroReleasePipelineExecutorTests
        HoroReleaseServiceTests
        HoroReleaseTargetMatrixTests
        HoroReleaseJobTrackerTests
        HoroReleaseProcessTests
        HoroProjectMigrationTests
        HoroProjectMigrationTransactionTests
        HoroProjectOpenServiceTests
        HoroRecentProjectInspectionServiceTests
        HoroProjectCreationServiceTests
        HoroEditorSettingsStoreTests
        HoroWorkspaceLayoutTests
        HoroWorkspacePanelHostTests
        HoroEditorSurfaceIdentityTests
        HoroSourceFileOpenServiceTests
        HoroUiCanvasDocumentTests
        HoroWorkspaceLayoutPersistenceTests
        HoroActivityBarLayoutTests
        HoroWorkspaceSplitterInteractionTests
        HoroEditorWorkspaceControllerTests
        HoroGameplayBehaviorFilenameModalStateTests
        HoroBuildReleaseModalSessionTests
        HoroNotificationServiceTests
        HoroEditorMenuModelTests
        HoroEditorStatusBarModelTests
        HoroHierarchyModelTests
        HoroEditorSelectionModelTests
        HoroEditorViewportModelTests
        HoroSourceSyntaxTests
        HoroHierarchyPanelRenderTests
        HoroHierarchyEditSessionTests
        HoroInspectorEditSessionTests
        HoroInspectorPanelRenderTests
        HoroGlobalDockPanelRenderTests
        HoroAssetBrowserInteractionSessionTests
        HoroEditorUiComponentsRenderTests
        HoroExtensionActivityViewTests
        HoroViewportPanelRenderTests
        HoroDataBusTests
        HoroFoundationResultTests
        HoroFoundationErrorCodeRegistryTests
        HoroFoundationModuleDescriptorTests
        HoroFoundationModuleHostCompositionTests
        HoroHostModuleCompositionTests
        HoroFoundationPathsTimeHandlesTests
        HoroFoundationCancellationProgressTests
        HoroFoundationConfigurationTests
        HoroFoundationDiagnosticsTests
        HoroFoundationValidationResultTests
        HoroFoundationJobSystemTests
        HoroPlatformTests
        HoroAndroidLifecycleTests
        HoroAndroidStorageTests
        HoroPlatformRequestTests
        HoroGameplayBuildServiceTests
        HoroEditorViewportSceneTests
        HoroSceneDocumentTests
        HoroSceneDocumentPersistenceTests
        HoroEditorViewportPickingTests
        HoroAssetSceneDropTests
        HoroRenderBackendRegistryTests
        HoroRenderAdapterTests
        HoroRenderDisplayTests
        HoroFramePacingTests
        HoroPresentModeTests
        HoroRenderSurfaceLifecycleTests
        HoroEditorPresentationSurfaceTests
        HoroRenderGraphTests
        HoroRenderGraphInspectionTests
        HoroRenderGraphLifetimeTests
        HoroTemporalHistoryTests
        HoroMotionHistoryTests
        HoroRenderResourceDescriptorTests
        HoroPipelinePreparationTests
        HoroPipelineCacheTests
        HoroShaderManifestTests
        HoroShaderPermutationTests
        HoroShaderReflectionTests
        HoroMaterialBindingTests
        HoroStandardPbrMaterialTests
        HoroStandardPbrPassPlanTests
        HoroLightCullingTests
        HoroLightFramePoolTests
        HoroShaderCompilerPipelineTests
        HoroRenderSubmissionTests
        HoroRenderFrontendTests
        HoroRenderMemoryBudgetTests
        HoroEditorViewportResourceTests
        HoroRuntimeLifecycleTests
        HoroRuntimeSaveIdentityTests
        HoroRuntimeSaveDiagnosticsTests
        HoroRuntimeSaveTelemetryTests
        HoroRuntimeSaveRootResolverTests
        HoroRuntimeSaveFilesystemLockTests
        HoroRuntimeSaveNamespaceTests
        HoroRuntimeSaveParticipantRegistryTests
        HoroRuntimeSaveCaptureSnapshotTests
        HoroRuntimeSaveRestoreTransactionTests
        HoroRuntimeUiIdentityTests
        HoroRuntimeUiImageResourceTests
        HoroRuntimeUiBindingTests
        HoroRuntimeUiBindingStoreTests
        HoroRuntimeUiBindingWriteTests
        HoroRuntimeUiDocumentTests
        HoroRuntimeUiCapabilityTests
        HoroRuntimeUiHotReloadTests
        HoroRuntimeUiSceneReconciliationTests
        HoroRuntimeUiScreenTransitionTests
        HoroRuntimeUiOverlayLifecycleTests
        HoroRuntimeUiHudAssociationTests
        HoroRuntimeUiLocalizationTests
        HoroRuntimeUiCanvasSpaceTests
        HoroRuntimeUiDiagnosticsTests
        HoroRuntimeUiAccessibilityTests
        HoroRuntimeUiElementTreeTests
        HoroRuntimeUiRenderSnapshotTests
        HoroRuntimeUiRenderGeometryTests
        HoroRuntimeUiLayoutTests
        HoroRuntimeUiLayoutClippingTests
        HoroRuntimeUiTextLayoutTests
        HoroRuntimeUiGlyphAtlasTests
        HoroRuntimeUiStyleTests
        HoroRuntimeUiAnimationTests
        HoroRuntimeUiAnimationIntegrationTests
        HoroRuntimeUiThemeTests
        HoroRuntimeUiHitTestingTests
        HoroRuntimeUiEventDispatchTests
        HoroRuntimeUiPointerCaptureTests
        HoroRuntimeUiActionsTests
        HoroRuntimeUiFeedbackTests
        HoroRuntimeUiScreenStackTests
        HoroRuntimeUiFocusGraphTests
        HoroRuntimeUiControlsTests
        HoroRuntimeUiTextShapingTests
        HoroRuntimeUiTextUnicodeTests
        HoroRuntimeUiUnicodeStartupTests
        HoroRuntimeUiUnicodeLifecycleTests
        HoroRuntimeSaveArchiveMetadataTests
        HoroRuntimeSaveArchiveFramingTests
        HoroRuntimeSaveArchiveFinalizationTests
        HoroRuntimeSaveArchiveReaderTests
        HoroRuntimeSaveArchiveProtectionTests
        HoroRuntimeSaveMigrationTests
        HoroRuntimeSaveCanonicalCodecTests
        HoroRuntimeSaveReferenceTests
        HoroRuntimeSaveSlotMetadataTests
        HoroRuntimeSaveSlotIndexTests
        HoroRuntimeSaveCloudRevisionMetadataTests
        HoroRuntimeSaveManagerProjectionTests
        HoroRuntimeSaveOperationTests
        HoroRuntimeSaveParticipationTests
        HoroRuntimePersistentEntityIdentityTests
        HoroRuntimeSaveableComponentStateTests
        HoroRuntimeRestoreReferenceTests
        HoroRuntimeSaveStorageAdapterTests
        HoroRuntimeSaveStoragePolicyTests
        HoroRuntimeSaveCommandsTests
        HoroRuntimeSaveOperationArbiterTests
        HoroRuntimeSaveAutosaveSchedulerTests
        HoroRuntimeSaveEventTriggersTests
        HoroRuntimeSaveSlotCommitTransactionTests
        HoroRuntimeSaveSlotLifecycleTests
        HoroRuntimeSaveSlotRecoveryTests
        HoroRuntimeSaveSafePointCoordinatorTests
        HoroRuntimeSaveProjectPolicyTests
        HoroRuntimeSaveTestCompositionsTests
        HoroRuntimeSceneTests
        HoroRuntimeSavedSceneBootstrapTests
        HoroAssetRegistryTests
        HoroAssetProviderTests
        HoroAssetCookTests
        HoroCookCatalogTests
        HoroHeadlessNullCookerTests
        HoroAssetCookCacheTests
        HoroAssetCookOutputTests
        HoroAssetCookServiceTests
        HoroAssetCookIntegrationTests
        HoroAssetImporterCatalogTests
        HoroAssetImportOperationTests
        HoroModularAssetImportIntegrationTests
        HoroObjMeshImporterTests
        HoroFbxMeshImporterTests
        HoroRenderOpenGLTests
        HoroRenderMetalTests
)

foreach (target IN LISTS HORO_CATCH_TEST_TARGETS)
    if (TARGET ${target})
        horo_register_catch_test(${target} LABELS "native")
    endif ()
endforeach ()

if (HORO_ENABLE_GPU_SMOKE_TESTS)
    if (TARGET HoroEditorViewportOpenGLSmoke)
        horo_register_catch_test(HoroEditorViewportOpenGLSmoke LABELS "gpu;display;opengl")
    endif ()
    if (TARGET HoroEditorViewportMetalSmoke)
        # Catch returns 4 when a hardware-dependent case is skipped (for example, HDR on an SDR display).
        horo_register_catch_test(HoroEditorViewportMetalSmoke
                LABELS "gpu;display;metal"
                PROPERTIES ENVIRONMENT "MTL_DEBUG_LAYER=1" SKIP_RETURN_CODE 4
        )
    endif ()
    if (TARGET HoroMetalUploadShutdownSmoke)
        horo_register_catch_test(HoroMetalUploadShutdownSmoke
                LABELS "gpu;display;metal"
                PROPERTIES ENVIRONMENT "MTL_DEBUG_LAYER=1"
        )
    endif ()
endif ()

add_executable(HoroFeatureBudgetReservationsPublicConsumer support/FeatureBudgetReservationsPublicConsumer.cpp)
target_compile_features(HoroFeatureBudgetReservationsPublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroFeatureBudgetReservationsPublicConsumer PRIVATE HoroEngine::WorldStreaming)
add_test(NAME HoroFeatureBudgetReservationsPublicConsumer COMMAND HoroFeatureBudgetReservationsPublicConsumer)
set_tests_properties(HoroFeatureBudgetReservationsPublicConsumer PROPERTIES LABELS "unit;world_streaming;headless")

add_executable(HoroScriptCapabilityPublicHeaderConsumer support/ScriptCapabilityPublicHeaderConsumer.cpp)
target_compile_features(HoroScriptCapabilityPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroScriptCapabilityPublicHeaderConsumer PRIVATE HoroEngine::Extensions)
add_test(NAME HoroScriptCapabilityPublicHeaderConsumer COMMAND HoroScriptCapabilityPublicHeaderConsumer)
set_tests_properties(HoroScriptCapabilityPublicHeaderConsumer PROPERTIES LABELS "unit;extensions;headless")



add_executable(HoroWorldPackageChunkPublicConsumer support/WorldPackageChunkPublicConsumer.cpp)
target_compile_features(HoroWorldPackageChunkPublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroWorldPackageChunkPublicConsumer PRIVATE HoroEngine::WorldStreaming)
add_test(NAME HoroWorldPackageChunkPublicConsumer COMMAND HoroWorldPackageChunkPublicConsumer)
set_tests_properties(HoroWorldPackageChunkPublicConsumer PROPERTIES LABELS "unit;world_streaming;headless")

add_executable(HoroCliOutputPublicHeaderConsumer support/CliOutputPublicHeaderConsumer.cpp)
target_compile_features(HoroCliOutputPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroCliOutputPublicHeaderConsumer PRIVATE HoroEngine::CliHost)
add_test(NAME HoroCliOutputPublicHeaderConsumer COMMAND HoroCliOutputPublicHeaderConsumer)
set_tests_properties(HoroCliOutputPublicHeaderConsumer PROPERTIES LABELS "cli;headless;sonar-coverage;ci-windows")
add_executable(HoroNavigationHostErrorTests unit/application/navigation/NavigationHostErrorTests.cpp
    unit/application/PlatformServicesCliHostTests.cpp
    unit/application/PrefabCliHostTests.cpp
    unit/application/AnimationHostErrorTests.cpp
    unit/extensions/ScriptModuleHostErrorTests.cpp
    "${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host/CliHostErrorTranslation.cpp"
    "${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host/CliHostInterrupts.cpp"
    "${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host/PlatformServicesCliHost.cpp"
    "${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host/PrefabCliHost.cpp"
    "${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host/NavigationCliHost.cpp")
target_compile_features(HoroNavigationHostErrorTests PRIVATE cxx_std_20)
target_link_libraries(HoroNavigationHostErrorTests PRIVATE HoroEngine::AnimationCookedAssets HoroEngine::Packages)
target_include_directories(HoroNavigationHostErrorTests PRIVATE "${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host")
target_compile_definitions(HoroNavigationHostErrorTests PRIVATE "$<TARGET_PROPERTY:horo-engine,COMPILE_DEFINITIONS>")
target_link_libraries(HoroNavigationHostErrorTests PRIVATE HoroNativeNavigationBakeHost HoroEngine::PlatformProjectIo HoroEngine::CliHost HoroEngine::HostErrors
    HoroEngine::NavigationBakeAutomation HoroEngine::PlatformProjectReadFiles HoroEngine::PlatformImmutableFileStorage HoroEngine::McpRegistry HoroEngine::Security HoroEngine::NavigationRecastDetour HoroEngine::CliNavigationAdapters HoroEngine::Extensions)
target_link_libraries(HoroNavigationHostErrorTests PRIVATE HoroEngine::PlatformServicesAuthoring)
target_link_libraries(HoroNavigationHostErrorTests PRIVATE HoroEngine::ProjectMutationGuard)
target_link_libraries(HoroNavigationHostErrorTests PRIVATE HoroEngine::ProjectSurfaceSettings HoroEngine::PrefabCookHost HoroNativePrefabCookHost)
horo_register_catch_test(HoroNavigationHostErrorTests LABELS "unit;navigation;cli;headless;ci-windows;sonar-coverage")

add_executable(HoroCliProductionOutputContract integration/CliProductionOutputContract.cpp)
target_compile_features(HoroCliProductionOutputContract PRIVATE cxx_std_20)
target_link_libraries(HoroCliProductionOutputContract PRIVATE HoroEngine::Platform nlohmann_json::nlohmann_json miniz)
target_link_libraries(HoroCliProductionOutputContract PRIVATE HoroEngine::PlatformServicesAuthoring)
target_link_libraries(HoroCliProductionOutputContract PRIVATE HoroEngine::ProjectMutationGuard HoroEngine::PrefabCookHost HoroEngine::SceneSource HoroEngine::AI)
add_dependencies(HoroCliProductionOutputContract horo-engine)
add_test(NAME HoroCliProductionOutputContract COMMAND HoroCliProductionOutputContract "$<TARGET_FILE:horo-engine>")
set_tests_properties(HoroCliProductionOutputContract PROPERTIES LABELS "cli;integration;headless;sonar-coverage;ci-windows" TIMEOUT 120)

add_executable(HoroCliMcpServeTests unit/cli/McpServeTests.cpp
    "${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host/McpServe.cpp")
target_compile_features(HoroCliMcpServeTests PRIVATE cxx_std_20)
target_include_directories(HoroCliMcpServeTests PRIVATE "${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host")
target_link_libraries(HoroCliMcpServeTests PRIVATE HoroEngine::McpController HoroEngine::CliHost HoroEngine::PackageApplication)
horo_register_catch_test(HoroCliMcpServeTests LABELS "unit;cli;mcp;headless")
add_test(NAME HoroCliMcpStdioContract COMMAND "${Python3_EXECUTABLE}"
    "${PROJECT_SOURCE_DIR}/tests/integration/cli_mcp_stdio_contract.py" "$<TARGET_FILE:horo-engine>")
set_tests_properties(HoroCliMcpStdioContract PROPERTIES LABELS "cli;mcp;integration;headless;ci-windows" TIMEOUT 90)
add_executable(HoroMixerDocumentTests unit/editor/MixerAssetDocumentTests.cpp)
target_link_libraries(HoroMixerDocumentTests PRIVATE HoroEngine::EditorServices)
horo_register_catch_test(HoroMixerDocumentTests LABELS "unit;editor;audio;headless")

add_executable(HoroAnimationGraphPublicHeaderConsumer support/AnimationGraphPublicHeaderConsumer.cpp)
target_compile_features(HoroAnimationGraphPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroAnimationGraphPublicHeaderConsumer PRIVATE HoroEngine::AnimationRuntime HoroEngine::AnimationApi HoroEngine::AnimationGraphSourceCodec)
add_test(NAME HoroAnimationGraphPublicHeaderConsumer COMMAND HoroAnimationGraphPublicHeaderConsumer)
set_tests_properties(HoroAnimationGraphPublicHeaderConsumer PROPERTIES LABELS "unit;animation;headless;public_headers;ci-windows")

add_executable(HoroPCGDocumentTests
        unit/editor/PCGGraphDocumentSaveTests.cpp
        unit/editor/PCGGraphAuthoringTests.cpp
        unit/editor/PCGGraphDocumentTests.cpp
        unit/editor/PCGGraphDocumentServiceTests.cpp
        unit/editor/PCGPreviewSessionTests.cpp)
target_compile_features(HoroPCGDocumentTests PRIVATE cxx_std_20)
target_link_libraries(HoroPCGDocumentTests PRIVATE HoroEngine::EditorServices)
horo_register_catch_test(HoroPCGDocumentTests LABELS "unit;editor;pcg;headless;sonar-coverage;ci-windows")

add_executable(HoroPCGDocumentPublicHeaderConsumer support/PCGDocumentPublicHeaderConsumer.cpp)
target_compile_features(HoroPCGDocumentPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPCGDocumentPublicHeaderConsumer PRIVATE HoroEngine::EditorServices)
add_test(NAME HoroPCGDocumentPublicHeaderConsumer COMMAND HoroPCGDocumentPublicHeaderConsumer)
set_tests_properties(HoroPCGDocumentPublicHeaderConsumer PROPERTIES LABELS "unit;editor;pcg;headless;public_headers;ci-windows")

add_executable(HoroPCGSceneBakeTests unit/editor/PCGSceneBakeTests.cpp)
target_compile_features(HoroPCGSceneBakeTests PRIVATE cxx_std_20)
target_link_libraries(HoroPCGSceneBakeTests PRIVATE HoroEngine::PCGSceneBake)
horo_register_catch_test(HoroPCGSceneBakeTests LABELS "unit;pcg;scene;headless;ci-windows;sonar-coverage")

add_executable(HoroPCGSceneBakeContractConsumer support/PCGSceneBakeContractConsumer.cpp)
target_compile_features(HoroPCGSceneBakeContractConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPCGSceneBakeContractConsumer PRIVATE HoroEngine::PCGSceneBake)
add_test(NAME HoroPCGSceneBakeContractConsumer COMMAND HoroPCGSceneBakeContractConsumer)
set_tests_properties(HoroPCGSceneBakeContractConsumer PROPERTIES LABELS "unit;pcg;scene;headless;public_headers;ci-windows")

add_executable(HoroPCGSceneAdapterTests unit/runtime/pcg/SceneOutputAdapterTests.cpp)
target_compile_features(HoroPCGSceneAdapterTests PRIVATE cxx_std_20)
target_link_libraries(HoroPCGSceneAdapterTests PRIVATE HoroEngine::PCGSceneAdapter)
horo_register_catch_test(HoroPCGSceneAdapterTests LABELS "unit;pcg;scene;headless;ci-windows;sonar-coverage")

add_executable(HoroPCGSceneOutputContractConsumer support/PCGSceneAdapterPublicHeaderConsumer.cpp)
target_compile_features(HoroPCGSceneOutputContractConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroPCGSceneOutputContractConsumer PRIVATE HoroEngine::PCGSceneAdapter)
add_test(NAME HoroPCGSceneOutputContractConsumer COMMAND HoroPCGSceneOutputContractConsumer)
set_tests_properties(HoroPCGSceneOutputContractConsumer PROPERTIES LABELS "unit;pcg;headless;public_headers;ci-windows")

add_test(NAME HoroSceneAllocationJunitPathContract
    COMMAND "${CMAKE_COMMAND}" "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/scene_junit_path_contract"
        "-DCTEST_COMMAND=${CMAKE_CTEST_COMMAND}"
        "-DPYTHON_EXECUTABLE=${Python3_EXECUTABLE}"
        "-DVERIFIER=${PROJECT_SOURCE_DIR}/scripts/dev.py"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/SceneAllocationJunitPathContract.cmake")
set_tests_properties(HoroSceneAllocationJunitPathContract PROPERTIES LABELS "unit;headless" TIMEOUT 30)

add_test(NAME HoroCharacterAllocationJunitPathContract
    COMMAND "${CMAKE_COMMAND}" "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/character_junit_path_contract"
        "-DCTEST_COMMAND=${CMAKE_CTEST_COMMAND}"
        -DPYTHON_EXECUTABLE=${Python3_EXECUTABLE}
        -DVERIFIER=${PROJECT_SOURCE_DIR}/scripts/dev.py
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CharacterAllocationJunitPathContract.cmake")
set_tests_properties(HoroCharacterAllocationJunitPathContract PROPERTIES LABELS "unit;headless" TIMEOUT 30)

add_executable(HoroInspectorBehaviorBindingTests unit/editor/InspectorBehaviorBindingTests.cpp)
target_compile_features(HoroInspectorBehaviorBindingTests PRIVATE cxx_std_20)
target_link_libraries(HoroInspectorBehaviorBindingTests PRIVATE HoroEngine::EditorModel Catch2::Catch2WithMain)
horo_register_catch_test(HoroInspectorBehaviorBindingTests LABELS "unit;editor;inspector;headless;ci-windows;sonar-coverage")

add_library(HoroInspectorBehaviorPublicHeaderConsumer OBJECT support/InspectorBehaviorPublicContract.cpp)
target_compile_features(HoroInspectorBehaviorPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroInspectorBehaviorPublicHeaderConsumer PRIVATE HoroEngine::EditorModel)
target_sources(HoroInspectorBehaviorBindingTests PRIVATE $<TARGET_OBJECTS:HoroInspectorBehaviorPublicHeaderConsumer>)

# Direct CTest contracts below also need the finalized CI and coverage memberships.
cmake_language(DEFER CALL horo_finalize_ci_suites)

add_library(HoroXRProjectSettingsConsumer OBJECT public_headers/XRProjectSettingsConsumer.cpp)
target_link_libraries(HoroXRProjectSettingsConsumer PRIVATE HoroEngine::XRRuntime)
add_executable(HoroXRFakeRuntimePublicHeaderConsumer public_headers/XRFakeRuntimeConsumer.cpp)
target_compile_features(HoroXRFakeRuntimePublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroXRFakeRuntimePublicHeaderConsumer PRIVATE HoroEngine::XRRuntime)
add_test(NAME HoroXRFakeRuntimePublicHeaderConsumer COMMAND HoroXRFakeRuntimePublicHeaderConsumer)
set_tests_properties(HoroXRFakeRuntimePublicHeaderConsumer PROPERTIES LABELS "unit;xr;headless")

add_executable(HoroTerrainResidencyTests unit/runtime/terrain/TerrainResidencyCacheTests.cpp)
target_compile_features(HoroTerrainResidencyTests PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainResidencyTests PRIVATE HoroEngine::TerrainStreaming)
horo_register_catch_test(HoroTerrainResidencyTests LABELS "unit;terrain;foliage;world_streaming;headless;lifecycle")
add_executable(HoroTerrainResidencyPublicHeaderConsumer support/TerrainResidencyPublicHeaderConsumer.cpp)
target_compile_features(HoroTerrainResidencyPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainResidencyPublicHeaderConsumer PRIVATE HoroEngine::TerrainStreaming)
add_test(NAME HoroTerrainResidencyPublicHeaderConsumer COMMAND HoroTerrainResidencyPublicHeaderConsumer)
set_tests_properties(HoroTerrainResidencyPublicHeaderConsumer PROPERTIES LABELS "unit;terrain;headless")

# Native cache composition remains test-owned; production model targets depend only on the Foundation contract.
foreach(_horo_cache_consumer IN ITEMS
    HoroAssetCookCacheTests
    HoroAssetCookIntegrationTests
    HoroAssetCookServiceTests
    HoroAudioCookTests
    HoroCharacterSceneProductTests
    HoroEditorPlaySessionControllerTests
    HoroEditorWorkspaceControllerTests
    HoroModularAssetImportIntegrationTests
    HoroNavigationAssetLoadingTests
    HoroNavigationBakeAdapterTests
    HoroNavigationBakeApplicationTests
    HoroNavigationBakeServiceTests
    HoroNavigationNativeContentTests
    HoroNavigationProjectBakeInputNativeTests
    HoroPhysicsTests
    HoroPrefabSceneCookHostTests
)
    if(TARGET ${_horo_cache_consumer})
        target_link_libraries(${_horo_cache_consumer} PRIVATE HoroEngine::PlatformImmutableFileStorage)
        target_include_directories(${_horo_cache_consumer} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
    endif()
endforeach()

target_sources(HoroRuntimeUiPublicHeaderConsumer PRIVATE support/RuntimeUiElementCatalogPublicContract.cpp)

add_executable(HoroWorldStreamingPreviewTests
        unit/editor/WorldStreamingPreviewTests.cpp
        unit/editor/WorldStreamingPreviewRuntimeTests.cpp)
target_link_libraries(HoroWorldStreamingPreviewTests PRIVATE HoroEngine::EditorModel)
target_include_directories(HoroWorldStreamingPreviewTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
horo_register_catch_test(HoroWorldStreamingPreviewTests LABELS "unit;headless;streaming_preview")
add_executable(HoroD3D12ResourceTests
        unit/runtime/renderer/D3D12ResourceTests.cpp
        unit/runtime/renderer/D3D12ResourceLifetimeTests.cpp
        unit/runtime/renderer/D3D12ResourceTestSupport.h
)
target_compile_features(HoroD3D12ResourceTests PRIVATE cxx_std_20)
target_link_libraries(HoroD3D12ResourceTests PRIVATE
        Catch2::Catch2WithMain HoroRenderD3D12TestingInternal)
if (WIN32)
    target_link_libraries(HoroD3D12ResourceTests PRIVATE d3d12 dxgi)
endif ()
horo_register_catch_test(HoroD3D12ResourceTests LABELS "native;renderer;d3d12;resources;qualification")

add_executable(HoroD3D12CommandTests
        unit/runtime/renderer/D3D12CommandAdmissionTests.cpp
        unit/runtime/renderer/D3D12CommandTests.cpp
        unit/runtime/renderer/D3D12CommandSynchronizationTests.cpp
        unit/runtime/renderer/D3D12CommandTestSupport.h
)
target_compile_features(HoroD3D12CommandTests PRIVATE cxx_std_20)
target_link_libraries(HoroD3D12CommandTests PRIVATE
        Catch2::Catch2WithMain HoroRenderD3D12TestingInternal)
if (WIN32)
    target_link_libraries(HoroD3D12CommandTests PRIVATE d3d12 dxgi)
endif ()
horo_register_catch_test(HoroD3D12CommandTests LABELS "native;renderer;d3d12;commands;qualification")

target_sources(HoroTerrainSculptProducerTests PRIVATE unit/editor/TerrainSurfaceRestorationTests.cpp)

add_executable(HoroShaderHotReloadServiceTests unit/application/ShaderHotReloadServiceTests.cpp)
target_compile_features(HoroShaderHotReloadServiceTests PRIVATE cxx_std_20)
target_link_libraries(HoroShaderHotReloadServiceTests PRIVATE HoroEngine::ShaderHotReload)
horo_register_catch_test(HoroShaderHotReloadServiceTests LABELS "unit;shader;headless")

add_executable(HoroShaderHotReloadHostTests unit/application/ShaderHotReloadHostTests.cpp)
target_compile_features(HoroShaderHotReloadHostTests PRIVATE cxx_std_20)
target_link_libraries(HoroShaderHotReloadHostTests PRIVATE HoroShaderHotReloadHostInternal
    HoroEditorViewportShaderRecipeInternal)
horo_register_catch_test(HoroShaderHotReloadHostTests LABELS "unit;shader;headless")

add_executable(HoroDirectionalShadowTests unit/runtime/renderer/DirectionalShadowTests.cpp)
target_compile_features(HoroDirectionalShadowTests PRIVATE cxx_std_20)
target_link_libraries(HoroDirectionalShadowTests PRIVATE HoroEngine::RenderApi)
horo_register_catch_test(HoroDirectionalShadowTests LABELS "unit;renderer;shadows;headless")

add_executable(HoroVulkanSampledReflectionTests unit/runtime/renderer/VulkanSampledReflectionTests.cpp)
target_compile_features(HoroVulkanSampledReflectionTests PRIVATE cxx_std_20)
target_link_libraries(HoroVulkanSampledReflectionTests PRIVATE HoroShaderReflectionCookInternal)
horo_register_catch_test(HoroVulkanSampledReflectionTests LABELS "unit;renderer;shader;headless")

add_executable(HoroVfxGpuReflectionTests unit/runtime/renderer/VfxGpuReflectionTests.cpp)
target_compile_features(HoroVfxGpuReflectionTests PRIVATE cxx_std_20)
target_compile_definitions(HoroVfxGpuReflectionTests PRIVATE
        HORO_VFX_GPU_REFLECTION_FIXTURE_PATH="${PROJECT_SOURCE_DIR}/tests/fixtures/shaders/vfx_gpu_compute_locked")
target_link_libraries(HoroVfxGpuReflectionTests PRIVATE HoroShaderReflectionCookInternal)
horo_register_catch_test(HoroVfxGpuReflectionTests LABELS "unit;renderer;vfx;shader;headless")

add_executable(HoroEditorVulkanShaderAssetsTests
    unit/editor/EditorVulkanShaderAssetsTests.cpp
    ${PROJECT_SOURCE_DIR}/apps/HoroEditor/app/EditorVulkanShaderAssets.cpp)
target_compile_features(HoroEditorVulkanShaderAssetsTests PRIVATE cxx_std_20)
target_include_directories(HoroEditorVulkanShaderAssetsTests PRIVATE
    "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroEditorVulkanShaderAssetsTests PRIVATE HoroEditorVulkanShaderInternal)
horo_register_catch_test(HoroEditorVulkanShaderAssetsTests LABELS "unit;renderer;shader;headless")

if(TARGET HoroMetalGraphExecutionSmoke AND TARGET HoroEditorViewportMetal)
    target_sources(HoroMetalGraphExecutionSmoke PRIVATE integration/renderer/MetalViewportShadowShaderSmoke.mm)
    target_include_directories(HoroMetalGraphExecutionSmoke PRIVATE "${PROJECT_SOURCE_DIR}/src/editor/renderer/metal")
    target_link_libraries(HoroMetalGraphExecutionSmoke PRIVATE HoroEngine::EditorViewportMetal)
endif()

if(APPLE AND TARGET HoroRenderOpenGLTests AND TARGET HoroEditorViewportOpenGL)
    target_sources(HoroRenderOpenGLTests PRIVATE integration/renderer/OpenGLViewportShadowShaderSmoke.cpp)
    target_include_directories(HoroRenderOpenGLTests PRIVATE "${PROJECT_SOURCE_DIR}/src/editor/renderer/opengl")
    target_link_libraries(HoroRenderOpenGLTests PRIVATE "-framework OpenGL")
    set_source_files_properties(integration/renderer/OpenGLViewportShadowShaderSmoke.cpp
        PROPERTIES COMPILE_DEFINITIONS GL_SILENCE_DEPRECATION)
endif()

target_sources(HoroEditorViewportSceneTests PRIVATE unit/editor/EditorViewportForwardLightingTests.cpp)
target_link_libraries(HoroEditorViewportSceneTests PRIVATE HoroEngine::EditorViewportLightingInternal)
include("${PROJECT_SOURCE_DIR}/cmake/HoroEditorClusteredLightingAssets.cmake")
horo_add_editor_clustered_lighting_assets_target()
add_executable(HoroEditorImageProviderHostTests unit/editor/EditorImageProviderHostTests.cpp)
target_compile_features(HoroEditorImageProviderHostTests PRIVATE cxx_std_20)
target_include_directories(HoroEditorImageProviderHostTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroEditorImageProviderHostTests PRIVATE HoroEditorImageProviderHostInternal
    HoroHostSignatureDocuments HoroEngine::Platform HoroEngine::RenderNull MbedTLS::mbedcrypto)
horo_register_catch_test(HoroEditorImageProviderHostTests LABELS "unit;renderer;headless")

add_executable(HoroEditorClusteredLightingAssetsTests unit/editor/EditorClusteredLightingAssetsTests.cpp)
add_executable(HoroEditorBaselineLightingAssetsTests unit/editor/EditorBaselineLightingAssetsTests.cpp)
target_compile_features(HoroEditorBaselineLightingAssetsTests PRIVATE cxx_std_20)
target_include_directories(HoroEditorBaselineLightingAssetsTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroEditorBaselineLightingAssetsTests PRIVATE HoroEditorBaselineLightingAssetsInternal)
horo_register_catch_test(HoroEditorBaselineLightingAssetsTests LABELS "unit;editor;renderer;shader;headless")
target_compile_features(HoroEditorClusteredLightingAssetsTests PRIVATE cxx_std_20)
target_include_directories(HoroEditorClusteredLightingAssetsTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroEditorClusteredLightingAssetsTests PRIVATE HoroEditorClusteredLightingAssetsInternal
    HoroEditorViewportShaderRecipeInternal)
horo_register_catch_test(HoroEditorClusteredLightingAssetsTests LABELS "unit;renderer;lighting;headless")

if(TARGET HoroEditorViewportMetalSmoke)
    target_sources(HoroEditorViewportMetalSmoke PRIVATE integration/renderer/EditorViewportMetalClusteredSmoke.mm)
    target_link_libraries(HoroEditorViewportMetalSmoke PRIVATE HoroEditorClusteredLightingAssetsInternal)
endif()

target_sources(HoroEditorClusteredLightingAssetsTests PRIVATE unit/editor/EditorViewportClusteredShaderParametersTests.cpp)
target_sources(HoroEditorClusteredLightingAssetsTests PRIVATE unit/editor/EditorViewportMatrixPackingTests.cpp)
target_sources(HoroEditorViewportSceneTests PRIVATE unit/editor/EditorLightingOptionsTests.cpp)
target_include_directories(HoroEditorViewportSceneTests PRIVATE "${PROJECT_SOURCE_DIR}/apps/HoroEditor/app")
target_link_libraries(HoroEditorViewportResourceTests PRIVATE HoroEngine::EditorViewportLightingInternal)

add_executable(HoroEditorClusteredLightingCookTests unit/editor/ClusteredLightingCookTests.cpp)
target_compile_features(HoroEditorClusteredLightingCookTests PRIVATE cxx_std_20)
target_include_directories(HoroEditorClusteredLightingCookTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroEditorClusteredLightingCookTests PRIVATE HoroEditorClusteredLightingCookInternal Catch2::Catch2WithMain)
horo_register_catch_test(HoroEditorClusteredLightingCookTests LABELS "unit;application;shader;headless")

add_executable(HoroAtomicShaderCookPackageTests unit/editor/AtomicShaderCookPackageTests.cpp)
target_compile_features(HoroAtomicShaderCookPackageTests PRIVATE cxx_std_20)
target_include_directories(HoroAtomicShaderCookPackageTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroAtomicShaderCookPackageTests PRIVATE HoroAtomicShaderCookPackageInternal)
horo_register_catch_test(HoroAtomicShaderCookPackageTests LABELS "unit;application;shader;headless")

add_executable(HoroVfxGpuCookTests unit/editor/VfxGpuCookTests.cpp)
target_compile_features(HoroVfxGpuCookTests PRIVATE cxx_std_20)
target_include_directories(HoroVfxGpuCookTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroVfxGpuCookTests PRIVATE HoroVfxGpuCookInternal Catch2::Catch2WithMain)
horo_register_catch_test(HoroVfxGpuCookTests LABELS "unit;application;shader;vfx;headless")
add_test(NAME HoroEditorClusteredLightingShaderCookContract
    COMMAND ${CMAKE_COMMAND} "-DCOOK=$<TARGET_FILE:HoroEditorClusteredLightingShaderCook>"
        "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/clustered-lighting-cook-contract"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ClusteredLightingCookContract.cmake")
set_tests_properties(HoroEditorClusteredLightingShaderCookContract PROPERTIES
    LABELS "application;shader;headless" RUN_SERIAL TRUE TIMEOUT 15)

if(TARGET HoroMetalGraphExecutionSmoke)
    target_sources(HoroMetalGraphExecutionSmoke PRIVATE integration/renderer/MetalExposureGpuSmoke.mm)
    target_link_libraries(HoroMetalGraphExecutionSmoke PRIVATE HoroExposureGpuCookInternal)
    target_include_directories(HoroMetalGraphExecutionSmoke PRIVATE "${PROJECT_SOURCE_DIR}/tests/support")
    target_sources(HoroMetalGraphExecutionSmoke PRIVATE
        integration/renderer/MetalClusteredMaterialGraphSmoke.mm
        integration/renderer/MetalClusteredMaterialGraphFixture.mm
        integration/renderer/MetalVfxGpuEndToEndSmoke.mm
        integration/renderer/MetalVfxGpuEndToEndFixture.mm
        integration/renderer/MetalVfxGpuEndToEndFixture.h
        integration/renderer/MetalVfxInstancedFrontendFixture.h
        integration/renderer/MetalVfxInstancedFrontendFixture.mm
        integration/renderer/MetalVfxInstancedFrontendSmoke.mm
        integration/renderer/MetalVfxGpuProgramsSmoke.mm)
    target_link_libraries(HoroMetalGraphExecutionSmoke PRIVATE HoroEngine::RenderFrontend
        HoroEditorClusteredLightingAssetsInternal HoroEditorViewportShaderRecipeInternal
        HoroRenderFrontendResourceAccessInternal HoroEngine::VfxApi HoroVfxGpuCookInternal)
    target_include_directories(HoroMetalGraphExecutionSmoke PRIVATE "${PROJECT_SOURCE_DIR}/tests")
    if(HORO_ENABLE_GPU_SMOKE_TESTS)
        add_test(NAME HoroMetalVfxGpuBudget COMMAND HoroMetalGraphExecutionSmoke "[vfx-budget]")
        set_tests_properties(HoroMetalVfxGpuBudget PROPERTIES
            LABELS "gpu;metal;renderer;vfx;qualification;performance" RUN_SERIAL TRUE TIMEOUT 120 SKIP_RETURN_CODE 4)
    endif()
endif()

if(TARGET HoroSdlMetalPresentationInternal AND TARGET HoroColorOutputCookInternal)
    add_executable(HoroMetalColorOutputSmoke integration/renderer/MetalColorOutputFrontendSmoke.mm)
    target_compile_features(HoroMetalColorOutputSmoke PRIVATE cxx_std_20)
    target_compile_options(HoroMetalColorOutputSmoke PRIVATE -fobjc-arc)
    target_include_directories(HoroMetalColorOutputSmoke PRIVATE "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(HoroMetalColorOutputSmoke PRIVATE Catch2::Catch2WithMain
        HoroEngine::RenderMetal HoroEngine::RenderFrontend HoroSdlMetalPresentationInternal
        HoroExposureGpuCookInternal HoroColorOutputCookInternal HoroColorOutputShaderRecipeInternal
        HoroRenderFrontendResourceAccessInternal nlohmann_json::nlohmann_json "-framework Metal")
    if(HORO_ENABLE_GPU_SMOKE_TESTS)
        horo_register_catch_test(HoroMetalColorOutputSmoke LABELS "integration;renderer;metal;color;gpu")
    endif()
endif()

if(TARGET HoroEditorViewportMetal AND TARGET HoroColorOutputPackageInternal)
    add_executable(HoroMetalEditorViewportColorSmoke
        integration/renderer/MetalEditorViewportColorSmoke.mm
        support/renderer/MetalEditorViewportColorFixture.mm)
    target_compile_features(HoroMetalEditorViewportColorSmoke PRIVATE cxx_std_20)
    target_compile_options(HoroMetalEditorViewportColorSmoke PRIVATE -fobjc-arc)
    target_include_directories(HoroMetalEditorViewportColorSmoke PRIVATE
        "${PROJECT_SOURCE_DIR}/src" "${PROJECT_SOURCE_DIR}/tests" "${PROJECT_SOURCE_DIR}/tests/support")
    target_link_libraries(HoroMetalEditorViewportColorSmoke PRIVATE Catch2::Catch2WithMain
        HoroEditorViewportMetal HoroEditorViewportColorInternal HoroColorOutputPackageInternal
        HoroEditorBaselineLightingAssetsInternal HoroEditorClusteredLightingAssetsInternal
        HoroSdlMetalPresentationInternal HoroEngine::RenderMetal HoroEngine::RenderFrontend
        HoroRenderFrontendResourceAccessInternal nlohmann_json::nlohmann_json "-framework Metal")
    if(HORO_ENABLE_GPU_SMOKE_TESTS)
        horo_register_catch_test(HoroMetalEditorViewportColorSmoke LABELS "integration;renderer;metal;color;gpu")
    endif()
    add_executable(HoroMetalEditorColorPipelineSmoke integration/renderer/MetalEditorColorPipelineSmoke.mm)
    target_compile_features(HoroMetalEditorColorPipelineSmoke PRIVATE cxx_std_20)
    target_compile_options(HoroMetalEditorColorPipelineSmoke PRIVATE -fobjc-arc)
    target_include_directories(HoroMetalEditorColorPipelineSmoke PRIVATE "${PROJECT_SOURCE_DIR}/src")
    target_link_libraries(HoroMetalEditorColorPipelineSmoke PRIVATE Catch2::Catch2WithMain
        HoroEditorViewportColorInternal HoroColorOutputPackageInternal HoroEditorViewportMetal
        HoroSdlMetalPresentationInternal HoroEngine::RenderMetal HoroEngine::RenderFrontend
        HoroRenderFrontendResourceAccessInternal nlohmann_json::nlohmann_json "-framework Metal")
    if(HORO_ENABLE_GPU_SMOKE_TESTS)
        horo_register_catch_test(HoroMetalEditorColorPipelineSmoke LABELS "integration;renderer;metal;color;gpu")
    endif()
endif()

target_sources(HoroShaderReflectionCookTests PRIVATE unit/runtime/renderer/RegisterRasterCapturedMetalTests.cpp)
target_link_libraries(HoroShaderReflectionCookTests PRIVATE HoroEditorViewportShaderRecipeInternal)

add_executable(HoroVfxGpuVulkanCookTests unit/editor/VfxGpuVulkanCookTests.cpp)
target_compile_features(HoroVfxGpuVulkanCookTests PRIVATE cxx_std_20)
target_link_libraries(HoroVfxGpuVulkanCookTests PRIVATE HoroVfxGpuVulkanCookInternal
    HoroAtomicShaderCookPackageInternal HoroHostSignatureDocuments MbedTLS::mbedcrypto)
horo_register_catch_test(HoroVfxGpuVulkanCookTests LABELS "unit;application;shader;vfx;headless")

add_executable(HoroVfxGpuVulkanReflectionTests unit/runtime/renderer/VfxGpuVulkanReflectionTests.cpp)
target_compile_features(HoroVfxGpuVulkanReflectionTests PRIVATE cxx_std_20)
target_compile_definitions(HoroVfxGpuVulkanReflectionTests PRIVATE
    HORO_VFX_GPU_REFLECTION_FIXTURE_PATH="${PROJECT_SOURCE_DIR}/tests/fixtures/shaders/vfx_gpu_compute_locked")
target_link_libraries(HoroVfxGpuVulkanReflectionTests PRIVATE HoroShaderReflectionCookInternal)
horo_register_catch_test(HoroVfxGpuVulkanReflectionTests LABELS "unit;renderer;shader;vfx;headless")

add_executable(HoroVfxGpuVulkanToolchainTests unit/runtime/renderer/VfxGpuVulkanToolchainTests.cpp)
target_compile_features(HoroVfxGpuVulkanToolchainTests PRIVATE cxx_std_20)
target_include_directories(HoroVfxGpuVulkanToolchainTests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
target_compile_definitions(HoroVfxGpuVulkanToolchainTests PRIVATE
    HORO_VFX_GPU_REFLECTION_FIXTURE_PATH="${PROJECT_SOURCE_DIR}/tests/fixtures/shaders/vfx_gpu_compute_locked")
target_link_libraries(HoroVfxGpuVulkanToolchainTests PRIVATE HoroEngine::ShaderCompilerToolchain HoroEngine::Platform)
horo_register_catch_test(HoroVfxGpuVulkanToolchainTests LABELS "unit;renderer;shader;vfx;headless")

# Reference SDK packages exercise real native activation and signed product CLI execution.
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
# A single private forwarder exposes the shape contract without granting the whole source tree.
set(native_service_test_include "${CMAKE_CURRENT_BINARY_DIR}/native-service-private")
file(MAKE_DIRECTORY "${native_service_test_include}/extensions/host")
file(WRITE "${native_service_test_include}/extensions/host/NativeExtensionServiceInternal.h"
    "#include \"${PROJECT_SOURCE_DIR}/src/extensions/host/NativeExtensionServiceInternal.h\"\n")
file(WRITE "${native_service_test_include}/extensions/host/ExtensionAbiValidation.h"
    "#include \"${PROJECT_SOURCE_DIR}/src/extensions/host/ExtensionAbiValidation.h\"\n")
target_include_directories(HoroNativeExtensionServiceTests PRIVATE "${native_service_test_include}" "${PROJECT_SOURCE_DIR}/tests/support")
target_link_libraries(HoroNativeExtensionServiceTests PRIVATE HoroEngine::Extensions Catch2::Catch2WithMain)
target_compile_definitions(HoroNativeExtensionServiceTests PRIVATE
    HORO_NATIVE_SERVICE_FAILURE_FIXTURE="$<TARGET_FILE:HoroNativeServiceFailureFixture>"
    HORO_NATIVE_SERVICE_PROVIDER_FIXTURE="$<TARGET_FILE:HoroNativeServiceProviderFixture>"
    HORO_NATIVE_SERVICE_CLIENT_FIXTURE="$<TARGET_FILE:HoroNativeServiceClientFixture>")
add_dependencies(HoroNativeExtensionServiceTests HoroNativeServiceFailureFixture HoroNativeServiceProviderFixture HoroNativeServiceClientFixture)
set(native_service_retention_case "Loaded service headless destruction on worker retains owner-only native finalization for restart")
add_test(NAME HoroNativeExtensionServiceTests COMMAND HoroNativeExtensionServiceTests "~${native_service_retention_case}")
add_test(NAME HoroNativeExtensionServiceOffLaneRetentionTests COMMAND HoroNativeExtensionServiceTests "${native_service_retention_case}")
set_tests_properties(HoroNativeExtensionServiceTests HoroNativeExtensionServiceOffLaneRetentionTests
    PROPERTIES TIMEOUT 60 LABELS "extensions;sdk;native;ci-windows")

add_executable(HoroReferenceExtensionActivation helpers/extensions/ReferenceExtensionActivation.cpp)
target_compile_features(HoroReferenceExtensionActivation PRIVATE cxx_std_20)
target_include_directories(HoroReferenceExtensionActivation PRIVATE "${PROJECT_SOURCE_DIR}/tests/support")
target_link_libraries(HoroReferenceExtensionActivation PRIVATE HoroEngine::Extensions HoroEngine::ExtensionLuaBindings)
add_executable(HoroReferenceExtensionCliTests unit/extensions/ReferenceExtensionCliTests.cpp
    "${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host/ExtensionScriptCliAuthentication.cpp"
    "${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host/ExtensionScriptCliSnapshot.cpp")
target_compile_features(HoroReferenceExtensionCliTests PRIVATE cxx_std_20)
target_include_directories(HoroReferenceExtensionCliTests PRIVATE
    "${PROJECT_SOURCE_DIR}/tests/support" "${PROJECT_SOURCE_DIR}/apps/horo-engine/cli_host")
target_link_libraries(HoroReferenceExtensionCliTests PRIVATE HoroEngine::CliHost HoroEngine::Extensions HoroEngine::Foundation
    HoroEngine::Platform HoroEngine::Security HoroHostSignatureDocuments MbedTLS::mbedcrypto Catch2::Catch2WithMain nlohmann_json::nlohmann_json)
add_dependencies(HoroReferenceExtensionCliTests horo-engine)
add_custom_target(HoroReferenceExtensionQualification DEPENDS HoroReferenceExtensionActivation
    HoroReferenceExtensionCliTests HoroNativeExtensionServiceTests HoroExtensionAuthorCiStage)
add_test(NAME HoroReferenceExtensionExamplesTest COMMAND "${CMAKE_COMMAND}"
    "-DHORO_REFERENCE_EXAMPLE_SOURCE=${PROJECT_SOURCE_DIR}/examples/modules"
    "-DHORO_EXTENSION_SDK_PACKAGE_DIR=${HORO_EXTENSION_SDK_PACKAGE_DIR}"
    "-DHORO_EXTENSION_VALIDATOR=$<TARGET_FILE:horo-extension-validate>"
    "-DHORO_EXTENSION_CONFORMANCE=$<TARGET_FILE:horo-extension-conformance>"
    "-DHORO_REFERENCE_ACTIVATION_TEST=$<TARGET_FILE:HoroReferenceExtensionActivation>"
    "-DHORO_REFERENCE_CLI_TEST=$<TARGET_FILE:HoroReferenceExtensionCliTests>"
    "-DHORO_REFERENCE_CLI=$<TARGET_FILE:horo-engine>"
    "-DHORO_TEST_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/reference-extension-examples"
    "-DCMAKE_GENERATOR=${CMAKE_GENERATOR}"
    "-DCMAKE_GENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
    "-DCMAKE_GENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
    "-DCMAKE_CTEST_COMMAND=${CMAKE_CTEST_COMMAND}"
    -P "${PROJECT_SOURCE_DIR}/tests/cmake/RunReferenceExtensionExamplesTest.cmake")
set_tests_properties(HoroReferenceExtensionExamplesTest PROPERTIES TIMEOUT 600 RUN_SERIAL TRUE LABELS "extensions;sdk;native;ci-windows")

# The Windows preset selects explicit CPU contracts by label.
set_property(TEST HoroExtensionSdkExternalConsumerTest HoroExtensionSdkReconfigureTest
    APPEND PROPERTY LABELS ci-windows)

# Canonical prefab source layers reuse the real authoring/document/cook owners.
target_sources(HoroPrefabTests PRIVATE unit/runtime/prefab/PrefabLayerOverrideTests.cpp)
target_link_libraries(HoroPrefabTests PRIVATE nlohmann_json::nlohmann_json)
target_sources(HoroSceneDocumentTests PRIVATE unit/editor/PrefabDocumentLayerTests.cpp support/AllocationProbe.cpp)
target_link_libraries(HoroSceneDocumentTests PRIVATE nlohmann_json::nlohmann_json)
target_sources(HoroPrefabSceneCookHostTests PRIVATE unit/application/PrefabLayerCookHostTests.cpp)
target_sources(HoroFoundationJsonTests PRIVATE unit/foundation/CanonicalJsonWriterTests.cpp support/AllocationProbe.cpp)
target_include_directories(HoroFoundationJsonTests PRIVATE "${PROJECT_SOURCE_DIR}/tests/support")

# Genuine two-VM module operations in both actual product owners.
include(HoroScriptModuleTests)

foreach(target IN ITEMS HoroCliProductionOutputContract HoroNavigationNativeCliTests HoroPackageApplicationTests
        HoroReferenceExtensionCliTests HoroModuleScriptProductHostTests)
    if(TARGET ${target})
        target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
        target_compile_definitions(${target} PRIVATE
            HORO_CLI_OUTPUT_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli/output-v1.json")
    endif()
endforeach()

# Genuine dynamic prefab reconstruction through the existing Save and Scene owners.
include(HoroPrefabPersistenceTests)


# Android window ownership and the distinct Vulkan 1.1 presentation protocol.
add_executable(HoroAndroidWindowHostTests unit/platform/AndroidWindowHostTests.cpp support/AllocationProbe.cpp)
target_include_directories(HoroAndroidWindowHostTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
target_compile_features(HoroAndroidWindowHostTests PRIVATE cxx_std_20)
target_link_libraries(HoroAndroidWindowHostTests PRIVATE HoroEngine::PlatformAndroidWindow Catch2::Catch2WithMain)
add_test(NAME HoroAndroidWindowHostTests COMMAND HoroAndroidWindowHostTests)
set_tests_properties(HoroAndroidWindowHostTests PROPERTIES LABELS "unit;platform;android;headless")

if(TARGET HoroRenderVulkanAndroid)
    add_executable(HoroRenderVulkanAndroidTests unit/runtime/renderer/VulkanAndroidBackendTests.cpp)
    target_compile_features(HoroRenderVulkanAndroidTests PRIVATE cxx_std_20)
    target_include_directories(HoroRenderVulkanAndroidTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
    target_link_libraries(HoroRenderVulkanAndroidTests PRIVATE
        HoroRenderVulkanAndroidTestingInternal Catch2::Catch2WithMain)
    add_test(NAME HoroRenderVulkanAndroidTests COMMAND HoroRenderVulkanAndroidTests)
    set_tests_properties(HoroRenderVulkanAndroidTests PROPERTIES LABELS "unit;renderer;vulkan;android;protocol;headless")
endif()

add_executable(HoroAndroidPresentationAdmissionTests unit/platform/AndroidPresentationAdmissionTests.cpp)
target_compile_features(HoroAndroidPresentationAdmissionTests PRIVATE cxx_std_20)
target_link_libraries(HoroAndroidPresentationAdmissionTests PRIVATE
    HoroAndroidPresentationAdmissionInternal HoroEngine::PlatformAndroidWindow Catch2::Catch2WithMain)
add_test(NAME HoroAndroidPresentationAdmissionTests COMMAND HoroAndroidPresentationAdmissionTests)
set_tests_properties(HoroAndroidPresentationAdmissionTests PROPERTIES LABELS "unit;platform;android;presentation;headless")

# Self-referential material batches preserve aggregate and completed-type span interoperation.
target_sources(HoroRenderApiPublicHeaderConsumer PRIVATE support/RenderMaterialBatchPublicContract.cpp)

# Explicitly manual long-running measurement cohort: never part of ALL, CTest, discovery, or ordinary GPU smoke selectors.
option(HORO_BUILD_METAL_VFX_BENCHMARK "Enable the isolated manual Metal VFX measurement executable" OFF)
if(HORO_BUILD_METAL_VFX_BENCHMARK)
    if(NOT APPLE OR NOT TARGET HoroSdlMetalPresentationInternal)
        message(FATAL_ERROR "Manual Metal VFX measurement requires the real Apple Metal/SDL presentation composition")
    endif()
    # Only these unchanged native contracts are shared by this selected-backend diagnostic fixture.
    # Preserve their relative include topology without exposing the implementation source root.
    set(_horo_metal_vfx_benchmark_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/metal-vfx-benchmark")
    foreach(header IN ITEMS
        editor/renderer/metal/SdlMetalPresentationPort.h
        runtime/renderer/modules/metal/MetalBackendModule.h
        runtime/renderer/modules/metal/MetalResourceInstances.h)
        get_filename_component(_horo_metal_vfx_header_directory "${header}" DIRECTORY)
        file(MAKE_DIRECTORY "${_horo_metal_vfx_benchmark_headers}/${_horo_metal_vfx_header_directory}")
        configure_file("${PROJECT_SOURCE_DIR}/src/${header}"
            "${_horo_metal_vfx_benchmark_headers}/${header}" COPYONLY)
    endforeach()
    add_library(HoroMetalVfxBenchmarkNativeHeadersInternal INTERFACE)
    target_include_directories(HoroMetalVfxBenchmarkNativeHeadersInternal INTERFACE "${_horo_metal_vfx_benchmark_headers}")
    target_link_libraries(HoroMetalVfxBenchmarkNativeHeadersInternal INTERFACE
        HoroEngine::RenderMetal HoroSdlMetalPresentationInternal HoroRenderFrontendResourceAccessInternal)
    add_executable(HoroMetalVfxInstancedBenchmark EXCLUDE_FROM_ALL
        benchmarks/vfx/MetalInstancedRenderingBenchmark.mm
        integration/renderer/MetalVfxInstancedFrontendFixture.mm)
    add_executable(HoroMetalVfxInstancedFunctionalSmoke EXCLUDE_FROM_ALL
        integration/renderer/MetalVfxInstancedFrontendSmoke.mm
        integration/renderer/MetalVfxInstancedFrontendFixture.mm)
    foreach(target IN ITEMS HoroMetalVfxInstancedBenchmark HoroMetalVfxInstancedFunctionalSmoke)
        target_compile_features(${target} PRIVATE cxx_std_20)
        target_compile_options(${target} PRIVATE -fobjc-arc)
        target_link_libraries(${target} PRIVATE Catch2::Catch2WithMain
            HoroEngine::RenderMetal HoroEngine::RenderFrontend HoroEngine::VfxApi
            HoroRenderFrontendResourceAccessInternal HoroShaderReflectionCookInternal
            HoroSdlMetalPresentationInternal HoroMetalVfxBenchmarkNativeHeadersInternal "-framework Metal")
    endforeach()
endif()
