include(HoroImGuiDependency)
include(HoroEditorDockBoundary)

set(_horo_dock_test_sources)
if(BUILD_TESTING)
    # Offscreen GUI fixtures construct the real settings snapshot.
    list(APPEND _horo_dock_test_sources
        cmake/PlatformFileApiPathTarget.cmake
        platform/code_query/Targets.cmake
        platform/file_storage/Targets.cmake
        editor/ServiceErrorsTargets.cmake
        editor/input/Targets.cmake
        editor/settings/Targets.cmake)
endif()

horo_add_isolated_sources(
    cmake/FoundationJsonTargets.cmake
    cmake/AssetIdentityTargets.cmake
    cmake/AssetPreviewContractTargets.cmake
    cmake/SceneIdentityTargets.cmake
    runtime/ai/SceneModelTargets.cmake
    runtime/ai/CoreTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    cmake/EditorWidgetContracts.cmake
    runtime/networking/CoreTargets.cmake
    application/network/DebuggerTargets.cmake
    application/gameplay/BuildContractsTargets.cmake
    editor/core/workspace/CommandContractTargets.cmake
    editor/core/workspace/DataBusTargets.cmake
    editor/core/workspace/PresentationTargets.cmake
    editor/core/document/RevisionTargets.cmake
    editor/core/source_document/SnapshotTargets.cmake
    editor/localization/Targets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/widgets/TableTargets.cmake
    editor/screens/workspace/assets/browser/ProjectionTargets.cmake
    editor/screens/workspace/assets/DropPolicyTargets.cmake
    editor/screens/workspace/panels/global_dock/Targets.cmake
    ${_horo_dock_test_sources})

horo_configure_editor_dock_build()
horo_add_isolated_tests(cmake/HoroEditorDockTests.cmake)
