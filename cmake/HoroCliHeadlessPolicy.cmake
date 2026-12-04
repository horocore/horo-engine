include_guard(GLOBAL)
include(HoroDependencyDirection)

# CPU-only hosts may use offline processing but cannot link presentation device backends.
function(horo_verify_cli_headless_dependencies root)
    horo_collect_linked_targets(targets "${root}")
    foreach(target IN LISTS targets)
        if(target MATCHES "^(HoroGui|HoroEditor|HoroThirdPartyImGui.*|HoroRender(OpenGL|Metal|Vulkan|D3D12)|imgui|glfw|glfw3|OpenGL::.*|Vulkan::.*)$"
           OR target MATCHES "^HoroAudio(Sdl3|PipeWire|NativeRuntime)$")
            message(FATAL_ERROR "CLI headless dependency violation: ${root} reaches ${target}")
        endif()
        if(root STREQUAL "horopak" AND target MATCHES "^Horo(Render.*|RuntimeScene.*|GameplayRuntime.*|Runtime|Physics.*|Audio.*|Network.*|Mcp.*)$")
            message(FATAL_ERROR "CLI headless dependency violation: packaging-only ${root} reaches ${target}")
        endif()
        if(root MATCHES "^Horo(CliHost|McpController)$"
                AND target MATCHES "^(HoroSecurity|mbedcrypto|mbedtls|mbedx509)$")
            message(FATAL_ERROR "CLI headless dependency violation: ${root} reaches the signature provider stack through ${target}")
        endif()
    endforeach()
endfunction()

function(horo_configure_host_protocol_build)
    horo_verify_cli_headless_dependencies(HoroCliHost)
    horo_verify_cli_headless_dependencies(HoroMcpController)
    horo_verify_isolated_links(HoroMcpController
        HoroMcpRegistry HoroMcpSession HoroSecureMemory HoroFoundationCore nlohmann_json)
    horo_verify_isolated_links(HoroWorkspaceLivePipeInternal HoroFoundationCore)
    horo_verify_isolated_links(HoroWorkspaceLiveProtocolInternal nlohmann_json)
    horo_verify_isolated_links(HoroWorkspaceLiveCliInternal HoroCliHost HoroHostErrors HoroFoundation
        HoroNativeCliInvocationInternal HoroWorkspaceLivePipeInternal HoroWorkspaceLiveProtocolInternal
        nlohmann_json Threads::Threads)
    horo_verify_isolated_links(HoroNativeCliInvocationInternal HoroCliHost HoroHostErrors HoroFoundation nlohmann_json Threads::Threads)
    add_custom_target(HoroHostProtocols DEPENDS HoroCliHost HoroMcpController HoroWorkspaceLiveCliInternal HoroNativeCliInvocationInternal)
    # App-owned client and transport headers are staged after the source inventory.
    horo_write_forwarded_header_inventory()
endfunction()
