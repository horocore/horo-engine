# Shared protocol suites for the full and standalone CLI/MCP library builds.

find_package(Threads REQUIRED)

add_executable(HoroHostErrorTranslationTests unit/hosts/ErrorTranslationTests.cpp)
target_link_libraries(HoroHostErrorTranslationTests PRIVATE HoroEngine::HostErrors nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroHostErrorTranslationTests LABELS "unit;hosts;headless")

add_executable(HoroCliCommandRegistryTests
        unit/cli/CliCommandRegistryTests.cpp
        unit/cli/CliProgressLifecycleTests.cpp
        unit/cli/CliOptionParserTests.cpp
        unit/cli/CliOutputPresenterTests.cpp
        unit/cli/CliDispatcherTests.cpp
)

target_compile_features(HoroCliCommandRegistryTests PRIVATE cxx_std_20)
target_compile_definitions(HoroCliCommandRegistryTests PRIVATE
    HORO_CLI_OUTPUT_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli/output-v1.json")
target_link_libraries(HoroCliCommandRegistryTests PRIVATE
    HoroEngine::CliHost HoroEngine::PlatformProcessContract nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroCliCommandRegistryTests LABELS "unit;cli;headless"
    WINDOWS_FOCUSED_OWNER HoroCliCommandRegistryTests
    LINUX_ISOLATED_PROFILE host-protocols
    LINUX_FOCUSED_SOURCES unit/cli/CliCommandRegistryTests.cpp unit/cli/CliProgressLifecycleTests.cpp
        unit/cli/CliDispatcherTests.cpp)
horo_verify_isolated_links(HoroCliCommandRegistryTests
    HoroCliHost HoroHostErrors HoroFoundation HoroPlatformProcessContract
    nlohmann_json Catch2WithMain Catch2 Threads::Threads)

add_executable(HoroCliHostLifecycleTests unit/cli/CliHostProgressPumpTests.cpp)
target_compile_features(HoroCliHostLifecycleTests PRIVATE cxx_std_20)
target_link_libraries(HoroCliHostLifecycleTests PRIVATE HoroNativeCliInvocationInternal Threads::Threads nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroCliHostLifecycleTests LABELS "unit;cli;headless;ci-windows;sonar-coverage")
horo_verify_isolated_links(HoroCliHostLifecycleTests HoroNativeCliInvocationInternal HoroCliHost HoroHostErrors HoroFoundation
    nlohmann_json Catch2WithMain Catch2 Threads::Threads)

add_executable(HoroWorkspaceLiveProtocolTests unit/editor/WorkspaceLiveProtocolTests.cpp)
target_link_libraries(HoroWorkspaceLiveProtocolTests PRIVATE HoroWorkspaceLiveProtocolInternal nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroWorkspaceLiveProtocolTests LABELS "unit;mcp;headless;ci-windows"
    WINDOWS_FOCUSED_OWNER HoroWorkspaceLiveProtocolTests)

add_executable(HoroWorkspaceLiveCliTests unit/cli/WorkspaceLiveCliTests.cpp)
target_link_libraries(HoroWorkspaceLiveCliTests PRIVATE
    HoroWorkspaceLiveCliInternal HoroWorkspaceLivePipeInternal
    HoroWorkspaceLiveProtocolInternal nlohmann_json::nlohmann_json Threads::Threads)
horo_register_catch_test(HoroWorkspaceLiveCliTests LABELS "unit;cli;headless;ci-windows"
    WINDOWS_FOCUSED_OWNER HoroWorkspaceLiveCliTests)
horo_verify_isolated_links(HoroWorkspaceLiveCliTests HoroWorkspaceLiveCliInternal HoroNativeCliInvocationInternal
    HoroWorkspaceLivePipeInternal HoroWorkspaceLiveProtocolInternal HoroCliHost HoroHostErrors HoroFoundation
    nlohmann_json Catch2WithMain Catch2 Threads::Threads)

add_executable(HoroMcpSessionTests
        unit/mcp/McpSessionTests.cpp
        unit/mcp/McpLocalTransportTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroMcpSessionTests PRIVATE cxx_std_20)
target_link_libraries(HoroMcpSessionTests PRIVATE HoroEngine::McpSession Threads::Threads)
add_dependencies(HoroMcpSessionTests HoroSecureMemoryPublicHeaderConsumer HoroMcpSessionPublicHeaderConsumer)
horo_register_catch_test(HoroMcpSessionTests LABELS "unit;mcp;headless")

add_executable(HoroMcpRegistryTests unit/mcp/McpToolRegistryTests.cpp)
target_compile_features(HoroMcpRegistryTests PRIVATE cxx_std_20)
target_link_libraries(HoroMcpRegistryTests PRIVATE HoroEngine::McpRegistry Threads::Threads)
horo_register_catch_test(HoroMcpRegistryTests LABELS "unit;mcp;headless")

add_executable(HoroMcpControllerTests
    unit/mcp/McpControllerTests.cpp
    unit/mcp/McpAuthorizationTests.cpp
)
target_compile_features(HoroMcpControllerTests PRIVATE cxx_std_20)
target_link_libraries(HoroMcpControllerTests PRIVATE HoroEngine::McpController Threads::Threads)
horo_register_catch_test(HoroMcpControllerTests LABELS "unit;mcp;headless")
