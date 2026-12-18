# Executable composition is grouped by its owning host. These includes share the
# apps/ directory scope so existing relative sources, generated interfaces and
# source properties keep their established identities.
if(WIN32 AND MSVC AND CMAKE_GENERATOR MATCHES "^Ninja")
    # Composition roots accumulate include paths from the modules they host.
    # Keep these arguments off the Windows process command line.
    set(CMAKE_NINJA_FORCE_RESPONSE_FILE ON)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/shared/workspace/Targets.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/shared/cmake/Composition.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/HoroEditor/cmake/Composition.cmake")

# Keep the Unix executable path apps/HoroEditor free for the linker.
if(HORO_BUILD_EDITOR_GUI OR BUILD_TESTING)
    add_subdirectory(HoroEditor/composition/agent editor-composition/agent)
    add_subdirectory(HoroEditor/composition/audio_preview editor-composition/audio_preview)
    add_subdirectory(HoroEditor/composition/update editor-composition/update)
    add_subdirectory(HoroEditor/composition/user_state editor-composition/user_state)
endif()
if(HORO_BUILD_EDITOR_GUI OR (BUILD_TESTING AND HORO_BUILD_NAVIGATION_RECAST_DETOUR))
    add_subdirectory(HoroEditor/composition/navigation editor-composition/navigation)
endif()
if(HORO_BUILD_EDITOR_GUI)
    add_subdirectory(HoroEditor/composition/render_graph editor-composition/render_graph)
endif()
include("${CMAKE_CURRENT_SOURCE_DIR}/horo-engine/cmake/Host.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/SdkTools.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/HoroEditor/cmake/Host.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/HoroEditor/cmake/ShaderTools.cmake")
