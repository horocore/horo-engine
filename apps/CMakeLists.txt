# Executable composition is grouped by its owning host. These includes share the
# apps/ directory scope so existing relative sources, generated interfaces and
# source properties keep their established identities.
if(WIN32 AND MSVC AND CMAKE_GENERATOR MATCHES "^Ninja")
    # Composition roots accumulate include paths from the modules they host.
    # Keep these arguments off the Windows process command line.
    set(CMAKE_NINJA_FORCE_RESPONSE_FILE ON)
endif()

add_library(HoroWorkspaceLivePipeInternal STATIC shared/workspace/WorkspaceLivePipe.cpp)
target_compile_features(HoroWorkspaceLivePipeInternal PUBLIC cxx_std_20)
set(workspace_pipe_headers "${CMAKE_CURRENT_BINARY_DIR}/workspace_pipe_headers")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/shared/workspace/WorkspaceLivePipe.h"
    "${workspace_pipe_headers}/WorkspaceLivePipe.h")
target_include_directories(HoroWorkspaceLivePipeInternal PUBLIC "$<BUILD_INTERFACE:${workspace_pipe_headers}>")
target_link_libraries(HoroWorkspaceLivePipeInternal PUBLIC HoroEngine::Foundation)
if(WIN32)
    target_link_libraries(HoroWorkspaceLivePipeInternal PRIVATE advapi32)
endif()

add_library(HoroWorkspaceLiveProtocolInternal STATIC shared/workspace/WorkspaceLiveProtocol.cpp)
target_compile_features(HoroWorkspaceLiveProtocolInternal PUBLIC cxx_std_20)
set(workspace_protocol_headers "${CMAKE_CURRENT_BINARY_DIR}/workspace_protocol_headers")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/shared/workspace/WorkspaceLiveProtocol.h"
    "${workspace_protocol_headers}/WorkspaceLiveProtocol.h")
target_include_directories(HoroWorkspaceLiveProtocolInternal PUBLIC "$<BUILD_INTERFACE:${workspace_protocol_headers}>")
target_link_libraries(HoroWorkspaceLiveProtocolInternal PUBLIC nlohmann_json::nlohmann_json)

include("${CMAKE_CURRENT_SOURCE_DIR}/shared/cmake/Composition.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/HoroEditor/cmake/Composition.cmake")
if(HORO_BUILD_EDITOR_GUI OR BUILD_TESTING)
    add_subdirectory(HoroEditor/composition/agent)
    add_subdirectory(HoroEditor/composition/audio_preview)
    add_subdirectory(HoroEditor/composition/update)
    add_subdirectory(HoroEditor/composition/user_state)
endif()
if(HORO_BUILD_EDITOR_GUI OR (BUILD_TESTING AND HORO_BUILD_NAVIGATION_RECAST_DETOUR))
    add_subdirectory(HoroEditor/composition/navigation)
endif()
if(HORO_BUILD_EDITOR_GUI)
    add_subdirectory(HoroEditor/composition/render_graph)
endif()
include("${CMAKE_CURRENT_SOURCE_DIR}/horo-engine/cmake/Host.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/SdkTools.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/HoroEditor/cmake/Host.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/HoroEditor/cmake/ShaderTools.cmake")
