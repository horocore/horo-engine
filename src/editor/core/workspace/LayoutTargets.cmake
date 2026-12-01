# Workspace clients share identities and snapshots without linking editor services.

add_library(HoroEditorWorkspaceLayout STATIC
        editor/core/workspace/layout/ActivityBarLayout.cpp
        editor/core/workspace/layout/WorkspaceLayout.cpp
        editor/core/workspace/layout/WorkspacePanelHost.cpp
        editor/core/workspace/layout/WorkspaceLayoutFileStore.cpp
        editor/core/workspace/layout/WorkspaceLayoutPersistence.cpp)
add_library(HoroEngine::EditorWorkspaceLayout ALIAS HoroEditorWorkspaceLayout)
target_compile_features(HoroEditorWorkspaceLayout PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorkspaceLayout
        PUBLIC HoroEngine::WorkspaceCommandContracts
        PRIVATE HoroEngine::Foundation)
