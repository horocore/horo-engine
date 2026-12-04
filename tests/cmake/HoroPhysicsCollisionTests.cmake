find_package(Threads REQUIRED)

add_executable(HoroPhysicsCollisionTests
        unit/runtime/physics/PhysicsBodyDescriptorTests.cpp
        unit/runtime/physics/PhysicsCompoundCookTests.cpp
        unit/runtime/physics/PhysicsConvexHullCookTests.cpp
        unit/runtime/physics/PhysicsTriangleMeshCookTests.cpp
        unit/runtime/physics/PhysicsHeightFieldCookTests.cpp
        unit/runtime/physics/PhysicsCookedShapeCacheTests.cpp
        unit/runtime/physics/PhysicsCookedShapeDescriptorTests.cpp
        unit/runtime/physics/PhysicsIdentityTests.cpp
        unit/runtime/physics/PhysicsMaterialAssetTests.cpp
        unit/runtime/physics/PhysicsPoseTests.cpp
        unit/runtime/physics/PhysicsShapeDescriptorTests.cpp
        unit/runtime/physics/PhysicsStepPolicyTests.cpp
        unit/runtime/physics/PhysicsWorldBudgetsTests.cpp
)
target_link_libraries(HoroPhysicsCollisionTests PRIVATE HoroEngine::PhysicsCollision Threads::Threads)
add_dependencies(HoroPhysicsCollisionTests HoroPhysicsCollisionPublicHeaderConsumer
    HoroPhysicsAuthoringPublicHeaderConsumer HoroPhysicsModelPublicHeaderConsumer)
horo_register_catch_test(HoroPhysicsCollisionTests LABELS "unit;physics;headless")
