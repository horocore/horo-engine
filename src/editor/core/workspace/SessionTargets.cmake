# Backend-neutral Editor workspace state and layout.
# Keep the staged internal include names used by the existing consumers.

include(editor/core/workspace/DataBusTargets.cmake)

add_library(HoroEditorViewportStateInternal STATIC
        editor/core/workspace/EditorViewportModel.cpp
        editor/core/workspace/EditorViewportModelErrors.cpp)
target_compile_features(HoroEditorViewportStateInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorViewportStateInternal PUBLIC
        HoroEngine::EditorDataBus HoroEditorScenePresentationValuesInternal)
set(_horo_viewport_state_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-viewport-state")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/core/workspace/EditorViewportModel.h"
    "${_horo_viewport_state_headers}/editor/project_model/EditorViewportModel.h")
target_include_directories(HoroEditorViewportStateInternal PUBLIC "${_horo_viewport_state_headers}")

add_library(HoroEditorSelectionStateInternal STATIC
        editor/core/workspace/EditorSelectionModel.cpp
        editor/core/workspace/EditorSelectionModelErrors.cpp)
target_compile_features(HoroEditorSelectionStateInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSelectionStateInternal PUBLIC HoroEngine::EditorDataBus HoroEngine::SceneIdentity)
set(_horo_selection_state_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-selection-state")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/core/workspace/EditorSelectionModel.h"
    "${_horo_selection_state_headers}/editor/project_model/EditorSelectionModel.h")
target_include_directories(HoroEditorSelectionStateInternal PUBLIC "${_horo_selection_state_headers}")

# Workspace clients share identities and snapshots without linking editor services.

add_library(HoroEditorWorkspaceLayout STATIC
        editor/core/workspace/layout/ActivityBarLayout.cpp
        editor/core/workspace/layout/WorkspaceLayout.cpp
        editor/core/workspace/layout/WorkspacePanelHost.cpp
        editor/core/workspace/layout/WorkspaceLayoutFileStore.cpp
        editor/core/workspace/layout/WorkspaceLayoutPersistence.cpp)
add_library(HoroEngine::EditorWorkspaceLayout ALIAS HoroEditorWorkspaceLayout)
target_compile_features(HoroEditorWorkspaceLayout PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorkspaceLayout PUBLIC HoroEngine::WorkspaceCommandContracts)
