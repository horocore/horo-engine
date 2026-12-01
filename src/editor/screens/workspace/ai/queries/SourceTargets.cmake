add_library(HoroEditorEnvironmentQuerySourceInternal STATIC
    editor/screens/workspace/ai/queries/EnvironmentQueryWorkspaceSource.cpp)
target_compile_features(HoroEditorEnvironmentQuerySourceInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorEnvironmentQuerySourceInternal
    PUBLIC HoroEngine::AI HoroEngine::AssetIdentity HoroEngine::AssetSourceTypes
        HoroEngine::SceneIdentity HoroEngine::WorkspaceCommandContracts HoroEditorDocumentRevisionInternal
    PRIVATE HoroEngine::AssetCookInputs HoroEngine::AssetSourcePublication)

set(_horo_environment_query_source_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-environment-query-source")
foreach(_horo_header EnvironmentQueryWorkspaceDocument.h EnvironmentQueryWorkspaceSource.h EnvironmentQuerySavedSource.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${_horo_header}"
        "${_horo_environment_query_source_headers}/editor/screens/workspace/ai/queries/${_horo_header}")
endforeach()
target_include_directories(HoroEditorEnvironmentQuerySourceInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_environment_query_source_headers}>")

horo_verify_isolated_links(HoroEditorEnvironmentQuerySourceInternal
    HoroAI HoroAISceneModel HoroFoundation HoroAssetIdentity HoroAssetSourceTypes
    HoroAssetCookInputs HoroAssetSourcePublication HoroAssetCatalog HoroAssetRegistrySnapshot
    HoroSceneIdentity HoroWorkspaceCommandContracts HoroEditorDocumentRevisionInternal nlohmann_json)
