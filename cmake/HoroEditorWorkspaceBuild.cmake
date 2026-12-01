horo_add_isolated_sources(
    cmake/AssetIdentityTargets.cmake
    cmake/SceneIdentityTargets.cmake
    audio/SceneModelTargets.cmake
    runtime/scene/ComponentValueTargets.cmake
    editor/core/workspace/ContractTargets.cmake
    editor/core/workspace/SessionTargets.cmake
    editor/core/workspace/DockRoutingTargets.cmake)

set(_horo_workspace_targets
    HoroEditorDataBus HoroEditorSelectionStateInternal HoroEditorViewportStateInternal HoroEditorWorkspaceLayout
    HoroEditorWorkspaceDockRoutingInternal)
foreach(target IN LISTS _horo_workspace_targets)
    set(workspace_services)
    if(target STREQUAL "HoroEditorWorkspaceLayout" OR target STREQUAL "HoroEditorWorkspaceDockRoutingInternal")
        list(APPEND workspace_services HoroFoundation)
    endif()
    horo_verify_isolated_links("${target}"
        ${_horo_workspace_targets} HoroWorkspaceCommandContracts HoroEditorScenePresentationValuesInternal
        HoroEditorViewportCameraInternal HoroSceneCameraContract HoroSceneColliderShapeContract
        HoroSceneIdentity HoroSceneComponentValues HoroAssetIdentity HoroFoundationCore
        HoroAudioSceneModel HoroUiSceneContracts ${workspace_services})
endforeach()
add_custom_target(HoroEditorWorkspace DEPENDS ${_horo_workspace_targets})
horo_add_isolated_tests(cmake/HoroEditorWorkspaceTests.cmake)
