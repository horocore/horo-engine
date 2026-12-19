#include "../../world/settings/PhysicsWorldBindingValidation.h"
#include "../solver/CanonicalWorldSettings.h"
#include "CanonicalPhysicsRuntimeInternal.h"
#include "Horo/Physics/PhysicsErrors.h"

#include <memory>
#include <new>
#include <span>

namespace Horo::Physics::Detail {
    namespace {
        /** @brief Compiles only validated enabled layers before installing native
         * callback adapters. */
        Result<void> CompileSimulationTable(CanonicalWorld &world, const PhysicsWorldSimulationBinding &simulation) {
            if (auto valid = ValidateWorldSimulationBinding(simulation); valid.HasError())
                return valid;
            world.simulation.binding = simulation;
            if (!simulation.schema)
                return Result<void>::Success();
            for (const auto &layer : simulation.schema->Layers()) {
                if (!layer.enabled)
                    continue;
                if (world.simulation.layerCount == world.simulation.layers.size())
                    return Result<void>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
                world.simulation.layers[world.simulation.layerCount++] = layer;
            }
            const auto layers = std::span{world.simulation.layers.data(), world.simulation.layerCount};
            for (std::size_t first = 0; first < layers.size(); ++first) {
                for (std::size_t second = 0; second < layers.size(); ++second) {
                    const auto response = simulation.schema->ResolvePair(layers[first].id, layers[second].id);
                    if (response.HasError())
                        return Result<void>::Failure(response.ErrorValue());
                    world.simulation.responses[(first + 1) * CanonicalSimulationTable::RowCount + second + 1] = response.Value();
                }
            }
            return Result<void>::Success();
        }

        /** @brief Reserve only after ownership is established so partial reservations unwind through the world owner. */
        void ReserveWorldStorage(CanonicalWorld &world) {
            world.query.fixtures.reserve(world.query.maximumFixtures);
            world.scene.shapes.reserve(world.scene.maximumShapes);
            world.scene.bodies.reserve(world.scene.maximumBodies);
            world.scene.constraints.reserve(world.scene.maximumConstraints);
            world.scene.disabledJointCollisionPairs.reserve(world.scene.maximumConstraints);
        }
    }  // namespace

    CanonicalWorld::CanonicalWorld(CanonicalRuntime &runtime, const std::uint32_t maximumBodies, const std::uint32_t maximumFixtures,
                                   const std::uint32_t maximumShapes, const std::uint32_t maximumConstraints)
        : owner(runtime), objectVsBroadPhase(simulation), objectPairs(simulation), contactListener(*this),
          scene(maximumBodies, maximumShapes, maximumConstraints), query(maximumFixtures, maximumBodies) {
        ++owner.resources.worlds;
    }

    /** @copydoc CreateCanonicalWorld */
    Result<CanonicalWorldHandle> CreateCanonicalWorld(const CanonicalRuntimeHandle runtime, const PhysicsWorldSettings &settings,
                                                      const CanonicalFailurePoint failurePoint,
                                                      const PhysicsWorldSimulationBinding &simulation) try {
        if (runtime.value == nullptr)
            return Result<CanonicalWorldHandle>::Failure(MakeError(PhysicsErrors::InvalidState));
        if (settings.Values().world.capacity.maximumBodies == 0)
            return Result<CanonicalWorldHandle>::Failure(MakeError(PhysicsErrors::OperationUnsupported,
                                                                   "Canonical broad-phase initialization requires non-zero body "
                                                                   "capacity."));
        const auto translated = TranslateCanonicalWorldSettings(settings);
        if (translated.HasError())
            return Result<CanonicalWorldHandle>::Failure(translated.ErrorValue());

        const auto &values = translated.Value();
        auto world = std::make_unique<CanonicalWorld>(*static_cast<CanonicalRuntime *>(runtime.value), values.maximumBodies,
                                                      settings.Values().budgets.maximumShapes, settings.Values().budgets.maximumShapes,
                                                      settings.Values().world.capacity.maximumConstraints);
        ReserveWorldStorage(*world);
        world->settingsIdentity = settings.Identity();
        if (const auto compiled = CompileSimulationTable(*world, simulation); compiled.HasError())
            return Result<CanonicalWorldHandle>::Failure(compiled.ErrorValue());
        world->native.scratch = std::make_unique<JPH::TempAllocatorImpl>(static_cast<std::size_t>(values.scratchBytes));
        ++world->owner.resources.scratchAllocators;
        if (failurePoint == CanonicalFailurePoint::ScratchCreated)
            return Result<CanonicalWorldHandle>::Failure(MakeError(PhysicsErrors::InitializationFailed, "Scratch creation stage."));
        world->native.jobs = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);
        ++world->owner.resources.jobSystems;
        if (failurePoint == CanonicalFailurePoint::JobsCreated)
            return Result<CanonicalWorldHandle>::Failure(
                MakeError(PhysicsErrors::InitializationFailed, "Serial job-dispatch creation stage."));
        world->native.system = std::make_unique<JPH::PhysicsSystem>();
        ++world->owner.resources.physicsSystems;
        world->native.system->Init(values.maximumBodies, 1, values.maximumBodyPairs, values.maximumContactConstraints,
                                   world->broadPhaseLayers, world->objectVsBroadPhase, world->objectPairs);
        world->native.system->SetPhysicsSettings(values.solver);
        world->continuousCollision.policy = {settings.Values().step.defaultMotionQuality,
                                             settings.Values().step.linearCastThresholdFraction,
                                             settings.Values().step.linearCastPenetrationFraction};
        world->native.system->SetGravity(values.gravity);
        world->native.system->SetContactListener(&world->contactListener);
        if (failurePoint == CanonicalFailurePoint::SystemInitialized)
            return Result<CanonicalWorldHandle>::Failure(
                MakeError(PhysicsErrors::InitializationFailed, "Native world initialization stage."));
        return Result<CanonicalWorldHandle>::Success(CanonicalWorldHandle{world.release()});
    } catch (const std::bad_alloc &) {  // Expose host allocation limits as world capacity errors.

        return Result<CanonicalWorldHandle>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
    }
}  // namespace Horo::Physics::Detail
