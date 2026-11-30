# CLI and MCP libraries shared by the standalone and full builds.

add_library(HoroHostErrors STATIC hosts/ErrorTranslation.cpp)
add_library(HoroEngine::HostErrors ALIAS HoroHostErrors)
target_compile_features(HoroHostErrors PUBLIC cxx_std_20)
target_link_libraries(HoroHostErrors PUBLIC HoroEngine::Foundation PRIVATE nlohmann_json::nlohmann_json)

include(security/SecureMemoryTargets.cmake)

add_library(HoroCliHost STATIC
        cli/CliCommandRegistry.cpp
        cli/CliCommandHelp.cpp
        cli/CliCommonOptions.cpp
        cli/CliDispatcher.cpp
        cli/CliExecutionLifecycle.cpp
        cli/CliErrors.cpp
        cli/CliOptionParser.cpp
        cli/CliInputValidation.cpp
        cli/CliOutputPresenter.cpp
)
add_library(HoroEngine::CliHost ALIAS HoroCliHost)
target_compile_features(HoroCliHost PUBLIC cxx_std_20)
target_link_libraries(HoroCliHost
        PUBLIC HoroEngine::Foundation HoroEngine::HostErrors
        PRIVATE nlohmann_json::nlohmann_json
)

add_library(HoroMcpSession STATIC
        mcp/McpAuditTelemetry.cpp
        mcp/McpAuthorization.cpp
        mcp/McpErrors.cpp
        mcp/McpJsonBounds.cpp
        mcp/McpSession.cpp
        mcp/McpInProcessAdapter.cpp
        mcp/McpLocalTransport.cpp
)
add_library(HoroEngine::McpSession ALIAS HoroMcpSession)
target_compile_features(HoroMcpSession PUBLIC cxx_std_20)
target_link_libraries(HoroMcpSession PUBLIC HoroEngine::Foundation HoroEngine::SecureMemory nlohmann_json::nlohmann_json)

add_library(HoroMcpRegistry STATIC mcp/McpToolRegistry.cpp)
add_library(HoroEngine::McpRegistry ALIAS HoroMcpRegistry)
target_compile_features(HoroMcpRegistry PUBLIC cxx_std_20)
target_link_libraries(HoroMcpRegistry PUBLIC HoroEngine::McpSession)

add_library(HoroMcpController STATIC mcp/McpController.cpp)
add_library(HoroEngine::McpController ALIAS HoroMcpController)
target_compile_features(HoroMcpController PUBLIC cxx_std_20)
target_link_libraries(HoroMcpController PUBLIC HoroEngine::McpRegistry)
