add_library(HoroEditorEnvironmentQueryAuthoringInternal STATIC
    editor/screens/workspace/ai/queries/EnvironmentQueryAuthoringView.cpp
    editor/screens/workspace/ai/queries/EnvironmentQueryGameplayTestView.cpp)
target_compile_features(HoroEditorEnvironmentQueryAuthoringInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorEnvironmentQueryAuthoringInternal
    PUBLIC HoroEngine::AI HoroEngine::PhysicsModel HoroEngine::WorkspaceCommandContracts HoroEditorDocumentRevisionInternal
    PRIVATE HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization)

set(_horo_environment_query_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-environment-query-authoring")
foreach(_horo_header EnvironmentQueryAuthoringView.h EnvironmentQueryChannelChoice.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${_horo_header}"
        "${_horo_environment_query_headers}/editor/screens/workspace/ai/queries/${_horo_header}")
endforeach()
target_include_directories(HoroEditorEnvironmentQueryAuthoringInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_environment_query_headers}>")
