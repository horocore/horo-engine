add_library(HoroPhysicsCollision STATIC
    "${CMAKE_CURRENT_LIST_DIR}/collision/PhysicsCollisionCooker.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/collision/PhysicsCollisionArtifact.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/collision/polyhedral/PhysicsCompoundArtifact.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/collision/polyhedral/PhysicsCompoundCook.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/collision/polyhedral/PhysicsConvexHullCook.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/collision/polyhedral/PhysicsConvexHullArtifact.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/collision/surfaces/PhysicsTriangleMeshCook.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/collision/surfaces/PhysicsTriangleMeshArtifact.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/collision/surfaces/PhysicsHeightFieldCook.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/collision/surfaces/PhysicsHeightFieldArtifact.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/collision/PhysicsCookedShapeCache.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/collision/PhysicsCookedShapeDescriptor.cpp"
)
add_library(HoroEngine::PhysicsCollision ALIAS HoroPhysicsCollision)
set_target_properties(HoroPhysicsCollision PROPERTIES EXPORT_NAME PhysicsCollision POSITION_INDEPENDENT_CODE ON)
target_compile_features(HoroPhysicsCollision PUBLIC cxx_std_20)
target_link_libraries(HoroPhysicsCollision PUBLIC HoroEngine::AssetCatalog HoroEngine::PhysicsModel HoroEngine::PhysicsAuthoring)
