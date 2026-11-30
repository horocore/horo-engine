add_library(HoroEditorUpdateSessionInternal STATIC UpdateExperienceSession.cpp)
target_compile_features(HoroEditorUpdateSessionInternal PUBLIC cxx_std_20)

set(session_headers "${CMAKE_CURRENT_BINARY_DIR}/include")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/UpdateExperienceSession.h"
    "${session_headers}/editor/update/UpdateExperienceSession.h")
target_include_directories(HoroEditorUpdateSessionInternal PUBLIC "$<BUILD_INTERFACE:${session_headers}>")
target_link_libraries(HoroEditorUpdateSessionInternal PUBLIC HoroEngine::Foundation)
