# Non-installed identity-domain validation bridge; inert include metadata, no reverse link to its owning model.
add_library(HoroPhysicsReferenceValidationInternal INTERFACE)
target_include_directories(HoroPhysicsReferenceValidationInternal INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime/scene/physics_validation>)

add_library(HoroPhysicsDiagnostics STATIC physics/model/diagnostics/PhysicsErrors.cpp)
add_library(HoroEngine::PhysicsDiagnostics ALIAS HoroPhysicsDiagnostics)
set_target_properties(HoroPhysicsDiagnostics PROPERTIES EXPORT_NAME PhysicsDiagnostics)
target_compile_features(HoroPhysicsDiagnostics PUBLIC cxx_std_20)
target_link_libraries(HoroPhysicsDiagnostics PUBLIC HoroEngine::Foundation)

add_library(HoroPhysicsAuthoring STATIC
        physics/model/body/PhysicsPose.cpp
        physics/model/body/PhysicsShapeDescriptor.cpp
        physics/model/surfaces/PhysicsMaterialAsset.cpp
        physics/model/body/PhysicsBodyDescriptor.cpp
        physics/model/identity/PhysicsIdentity.cpp
        physics/world/settings/PhysicsStepPolicy.cpp
        physics/world/settings/PhysicsWorldBudgets.cpp
)
add_library(HoroEngine::PhysicsAuthoring ALIAS HoroPhysicsAuthoring)
set_target_properties(HoroPhysicsAuthoring PROPERTIES EXPORT_NAME PhysicsAuthoring)
target_compile_features(HoroPhysicsAuthoring PUBLIC cxx_std_20)
target_link_libraries(HoroPhysicsAuthoring PUBLIC HoroEngine::Foundation HoroEngine::AssetIdentity HoroEngine::PhysicsDiagnostics)

add_library(HoroPhysicsModel STATIC
        physics/collision/PhysicsCollisionSchema.cpp
        physics/model/surfaces/SurfaceMaterial.cpp
        physics/model/identity/PhysicsFilterIdentity.cpp
        runtime/scene/PhysicsSceneComponents.cpp
        runtime/scene/CharacterSceneComponents.cpp
)
add_library(HoroEngine::PhysicsModel ALIAS HoroPhysicsModel)
set_target_properties(HoroPhysicsModel PROPERTIES EXPORT_NAME PhysicsModel)
target_compile_features(HoroPhysicsModel PUBLIC cxx_std_20)
target_link_libraries(HoroPhysicsModel PUBLIC HoroEngine::Foundation HoroEngine::AssetIdentity
        HoroEngine::SceneIdentity HoroEngine::PhysicsDiagnostics)
# Include-only bridge: static PRIVATE link edges leak into the build-tree Gameplay SDK export (CMake 3.25).
target_include_directories(HoroPhysicsModel PRIVATE
        $<TARGET_PROPERTY:HoroPhysicsReferenceValidationInternal,INTERFACE_INCLUDE_DIRECTORIES>)
