add_library(HoroPhysics STATIC
        physics/world/settings/PhysicsWorldBindingValidation.h
        physics/character/events/CharacterEventProjectionInternal.h
        physics/character/events/CharacterEventProjection.cpp
        physics/character/query/CharacterSurfaceInternal.h
        physics/character/events/CharacterWorldEvents.cpp
        physics/character/query/CharacterClearanceQuery.cpp
        physics/character/controller/CharacterControllerContracts.cpp
        physics/character/query/CharacterQueryContext.cpp
        physics/character/diagnostics/CharacterDebugSnapshot.cpp
        physics/character/diagnostics/CharacterDebugStorageInternal.h
        physics/character/query/CharacterPhysicsQueryAdapter.cpp
        physics/character/platform/CharacterPlatformAttachmentValidation.cpp
        physics/character/platform/CharacterPlatformAttachmentValidation.h
        physics/character/diagnostics/CharacterDiagnostics.cpp
        physics/character/controller/CharacterErrors.cpp
        physics/character/diagnostics/CharacterMetrics.cpp
        physics/character/controller/CharacterControllerRegistry.h
        physics/character/controller/CharacterFastPathStorage.h
        physics/character/controller/CharacterCapability.cpp
        physics/character/controller/CharacterCapabilityInternal.h
        physics/character/runtime/CharacterWorld.cpp
        physics/character/runtime/CharacterWorldCheckpoint.cpp
        physics/character/runtime/CharacterStateCodec.cpp
        physics/character/runtime/CharacterStateProjection.cpp
        physics/character/runtime/CharacterPortableRestore.cpp
        physics/character/runtime/CharacterWorldResimulation.cpp
        physics/character/runtime/CharacterWorldCommandPipeline.cpp
        physics/character/runtime/CharacterWorldCommandInternal.h
        physics/character/movement/CharacterWorldMovementInternal.h
        physics/character/movement/CharacterSlopeInternal.h
        physics/character/movement/CharacterWorldSweepInternal.h
        physics/character/movement/CharacterWorldStepInternal.h
        physics/character/platform/CharacterWorldPlatformInternal.h
        physics/character/platform/CharacterWorldCarryInternal.h
        physics/character/query/CharacterSweepPlanesInternal.h
        physics/character/runtime/CharacterWorldInternal.h
        physics/character/runtime/CharacterWorldPeersInternal.h
        physics/character/movement/CharacterWorldPlacementInternal.h
        physics/character/movement/CharacterWorldShapeInternal.h
        physics/character/controller/CharacterWorldSettings.cpp
        physics/model/identity/GenerationalSlotStorage.h
        physics/model/body/PhysicsBodyDynamics.cpp
        physics/model/identity/PhysicsCapabilities.cpp
        physics/model/body/PhysicsConstraintDescriptor.cpp
        physics/internal/PhysicsStaticTileExecution.h
        physics/scene/publication/PhysicsStaticTileAdmission.cpp
        physics/model/diagnostics/PhysicsDiagnostics.cpp
        physics/model/diagnostics/PhysicsDebugSnapshot.cpp
        physics/model/identity/PhysicsDeterminismPolicy.cpp
        physics/events/PhysicsEventProjection.cpp
        physics/events/PhysicsEventProjection.h
        physics/model/identity/PhysicsHandleRegistry.h
        physics/model/diagnostics/PhysicsMetrics.cpp
        physics/model/body/PhysicsMassProperties.cpp
        physics/world/query/PhysicsQuery.cpp
        physics/model/diagnostics/PhysicsSaturatingAdd.h
        physics/world/settings/PhysicsTransformAuthority.cpp
        physics/world/settings/PhysicsTransformContracts.cpp
        physics/internal/CharacterBodyPush.h
        physics/character/runtime/CharacterWorldPush.cpp
        physics/PhysicsWorld.cpp
        physics/world/query/PhysicsWorldQuery.cpp
        physics/world/query/PhysicsQueryEventCapability.cpp
        physics/PhysicsWorldInternal.h
        physics/world/lifecycle/PhysicsWorldScene.cpp
        physics/world/lifecycle/PhysicsWorldTickHelpers.h
        physics/world/settings/PhysicsWorldDescriptor.cpp
        physics/world/settings/PhysicsWorldSettings.cpp
)
add_library(HoroEngine::Physics ALIAS HoroPhysics)
target_compile_features(HoroPhysics PUBLIC cxx_std_20)
target_link_libraries(HoroPhysics PUBLIC HoroEngine::Foundation HoroEngine::AssetCatalog HoroEngine::PhysicsModel HoroEngine::PhysicsCollision)

if(HORO_BUILD_PHYSICS_NATIVE)
    set(_horo_physics_native_runtime_sources
        physics/canonical/runtime/CanonicalPhysicsRuntime.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimeContinuousCollision.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimeBodyCreation.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimeSceneBatch.cpp
        physics/canonical/diagnostics/CanonicalPhysicsRuntimeDebug.cpp
        physics/canonical/diagnostics/CanonicalPhysicsRuntimeContainment.cpp
        physics/canonical/diagnostics/CanonicalPhysicsRuntimeDiagnostics.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimeEvents.cpp
        physics/canonical/query/CanonicalPhysicsRuntimeQuery.cpp
        physics/canonical/query/CanonicalPhysicsRuntimeQueryFrame.cpp
        physics/canonical/query/CanonicalPhysicsRuntimeQueryResident.cpp
        physics/canonical/query/CanonicalPhysicsRuntimeQueryAuthority.cpp
        physics/canonical/query/CanonicalPhysicsRuntimeQueryBridge.cpp
        physics/canonical/diagnostics/CanonicalPhysicsRuntimeReadback.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimePush.cpp
        physics/canonical/scene/CanonicalPhysicsRuntimeScene.cpp
        physics/canonical/solver/CanonicalSolver.cpp
        physics/canonical/solver/CanonicalWorldSettings.cpp)
    # Horo's owner and table reservations need normal C++ unwinding on allocation failure.
    # The solver and the remaining native adapter sources keep their no-exception policy.
    set(_horo_physics_world_preparation physics/canonical/runtime/CanonicalWorldPreparation.cpp)
    target_sources(HoroPhysics PRIVATE ${_horo_physics_native_runtime_sources} ${_horo_physics_world_preparation})
    set_source_files_properties(${_horo_physics_world_preparation} PROPERTIES
        COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/GR->;$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-fno-rtti>")
    target_link_libraries(HoroPhysics PRIVATE Jolt)
    set_source_files_properties(
        ${_horo_physics_native_runtime_sources}
        PROPERTIES
        COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/GR-;/EHs-c->;$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-fno-rtti;-fno-exceptions>")
else()
    target_sources(HoroPhysics PRIVATE physics/canonical/runtime/CanonicalPhysicsRuntimeOmitted.cpp physics/canonical/solver/CanonicalSolverOmitted.cpp)
endif()
