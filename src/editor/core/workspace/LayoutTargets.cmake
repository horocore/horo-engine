# The dock tree and activity order are usable by headless presenters.

add_library(HoroEditorWorkspaceLayoutModel STATIC
        editor/core/workspace/layout/ActivityBarLayout.cpp
        editor/core/workspace/layout/WorkspaceLayout.cpp
        editor/core/workspace/layout/WorkspacePanelPresentation.cpp)
add_library(HoroEngine::EditorWorkspaceLayoutModel ALIAS HoroEditorWorkspaceLayoutModel)
target_compile_features(HoroEditorWorkspaceLayoutModel PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorkspaceLayoutModel PUBLIC HoroEngine::WorkspaceCommandContracts)
horo_verify_isolated_links(HoroEditorWorkspaceLayoutModel HoroWorkspaceCommandContracts HoroFoundationCore)

add_library(HoroEditorWorkspaceLayout STATIC
        editor/core/workspace/layout/WorkspacePanelHost.cpp
        editor/core/workspace/layout/WorkspaceLayoutFileStore.cpp
        editor/core/workspace/layout/WorkspaceLayoutPersistence.cpp)
add_library(HoroEngine::EditorWorkspaceLayout ALIAS HoroEditorWorkspaceLayout)
target_compile_features(HoroEditorWorkspaceLayout PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorkspaceLayout
        PUBLIC HoroEngine::EditorWorkspaceLayoutModel
        PRIVATE HoroEngine::Foundation)
