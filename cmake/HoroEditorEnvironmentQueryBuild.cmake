include(HoroImGuiDependency)

set(query_test_sources)
if(BUILD_TESTING)
    list(APPEND query_test_sources editor/core/document/InfrastructureTargets.cmake)
endif()

horo_add_isolated_sources(
    cmake/AuthoringCommonTargets.cmake
    cmake/AssetCatalogTargets.cmake
    cmake/AssetCookInputTargets.cmake
    cmake/SceneIdentityTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/EditorWidgetContracts.cmake
    physics/ModelTargets.cmake
    runtime/ai/SceneModelTargets.cmake
    runtime/ai/CoreTargets.cmake
    editor/core/document/RevisionTargets.cmake
    editor/core/workspace/CommandContractTargets.cmake
    editor/localization/Targets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/screens/workspace/ai/queries/AuthoringTargets.cmake
    editor/screens/workspace/ai/queries/SourceTargets.cmake
    ${query_test_sources})

horo_verify_isolated_links(HoroEditorEnvironmentQueryAuthoringInternal
    HoroAI HoroAISceneModel HoroFoundation HoroAssetIdentity HoroSceneIdentity HoroPhysicsModel HoroPhysicsDiagnostics
    HoroWorkspaceCommandContracts HoroEditorDocumentRevisionInternal HoroEditorDesignSystem HoroEditorLocalization
    HoroEditorUiLayout HoroEditorTheme HoroEditorIcons HoroEditorControlMetadataInternal HoroEditorGuiLiveApi
    HoroInputPresentation HoroUiAccessibilityTypes HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
horo_add_isolated_tests(cmake/HoroEditorEnvironmentQueryTests.cmake)
