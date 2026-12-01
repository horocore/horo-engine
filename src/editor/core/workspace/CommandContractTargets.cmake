add_library(HoroWorkspaceCommandContracts STATIC
    editor/core/workspace/EditorSurfaceIdentity.cpp
    editor/core/workspace/WorkspaceDocumentErrors.cpp)
add_library(HoroEngine::WorkspaceCommandContracts ALIAS HoroWorkspaceCommandContracts)
target_compile_features(HoroWorkspaceCommandContracts PUBLIC cxx_std_20)
target_link_libraries(HoroWorkspaceCommandContracts PUBLIC HoroEngine::FoundationCore)
