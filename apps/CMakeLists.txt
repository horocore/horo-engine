# Executable composition is grouped by its owning host. These includes share the
# apps/ directory scope so existing relative sources, generated interfaces and
# source properties keep their established identities.
add_library(HoroWorkspaceLivePipeInternal STATIC shared/workspace/WorkspaceLivePipe.cpp)
target_compile_features(HoroWorkspaceLivePipeInternal PUBLIC cxx_std_20)
target_include_directories(HoroWorkspaceLivePipeInternal PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/shared/workspace")
target_link_libraries(HoroWorkspaceLivePipeInternal PUBLIC HoroEngine::Foundation)
if(WIN32)
    target_link_libraries(HoroWorkspaceLivePipeInternal PRIVATE advapi32)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/shared/cmake/Composition.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/HoroEditor/cmake/Composition.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/horo-engine/cmake/Host.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/SdkTools.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/HoroEditor/cmake/Host.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/HoroEditor/cmake/ShaderTools.cmake")
