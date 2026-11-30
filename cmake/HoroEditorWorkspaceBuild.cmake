horo_add_isolated_sources(
    cmake/AssetIdentityTargets.cmake
    cmake/SceneIdentityTargets.cmake
    audio/SceneModelTargets.cmake
    runtime/navigation/AuthoringTargets.cmake
    physics/ModelTargets.cmake
    runtime/scene/AuthoringTargets.cmake
    editor/core/workspace/ContractTargets.cmake
    editor/core/workspace/SessionTargets.cmake)

set(_horo_workspace_targets
    HoroEditorDataBus HoroEditorSelectionStateInternal HoroEditorViewportStateInternal HoroEditorWorkspaceLayout)
foreach(target IN LISTS _horo_workspace_targets)
    horo_verify_isolated_links("${target}"
        ${_horo_workspace_targets} HoroWorkspaceCommandContracts HoroEditorScenePresentationValuesInternal
        HoroSceneIdentity HoroSceneAuthoring HoroScenePrimitiveCatalog HoroAssetIdentity HoroFoundation
        HoroAudioSceneModel HoroNavigationAuthoringModel HoroPhysicsAuthoring HoroPhysicsModel HoroUiSceneContracts)
endforeach()
add_custom_target(HoroEditorWorkspace DEPENDS ${_horo_workspace_targets})
horo_add_isolated_tests(cmake/HoroEditorWorkspaceTests.cmake)
