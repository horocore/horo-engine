add_library(HoroEditorProjectCreationViewInternal STATIC editor/screens/project_creation/ProjectCreationView.cpp)
target_compile_features(HoroEditorProjectCreationViewInternal PUBLIC cxx_std_20)
if(WIN32)
    target_compile_definitions(HoroEditorProjectCreationViewInternal PRIVATE NOMINMAX)
    target_include_directories(HoroEditorProjectCreationViewInternal PRIVATE "${PROJECT_SOURCE_DIR}/vendor/pfd")
endif()
target_link_libraries(HoroEditorProjectCreationViewInternal
    PUBLIC HoroEditorGuiContext HoroEngine::EditorProjectCreationController HoroEditorRendererAvailabilityInternal
        HoroEngine::EditorLocalization HoroEngine::Input HoroEngine::EditorTheme
    PRIVATE HoroEngine::EditorDesignSystem HoroEngine::Foundation)

set(_horo_project_creation_view_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-project-creation-view")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/ProjectCreationView.h"
    "${_horo_project_creation_view_headers}/editor/screens/project_creation/ProjectCreationView.h")
target_include_directories(HoroEditorProjectCreationViewInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_project_creation_view_headers}>")
