add_library(HoroEditorColliderPresentation STATIC editor/core/collider/ColliderGeometry.cpp)
add_library(HoroEngine::EditorColliderPresentation ALIAS HoroEditorColliderPresentation)
target_compile_features(HoroEditorColliderPresentation PUBLIC cxx_std_20)
target_link_libraries(HoroEditorColliderPresentation
    PUBLIC HoroEngine::PhysicsModel HoroEngine::FoundationCore HoroEngine::SceneIdentity
    PRIVATE HoroEngine::EditorSceneTransactionContracts HoroEngine::PhysicsAuthoring)
