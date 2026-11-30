add_library(HoroEditorServiceErrorsInternal STATIC editor/EditorServiceErrors.cpp)
target_compile_features(HoroEditorServiceErrorsInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorServiceErrorsInternal PUBLIC HoroEngine::Foundation)

set(_horo_editor_service_error_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-service-errors")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/EditorServiceErrors.h"
    "${_horo_editor_service_error_headers}/editor/EditorServiceErrors.h")
target_include_directories(HoroEditorServiceErrorsInternal INTERFACE "${_horo_editor_service_error_headers}")
