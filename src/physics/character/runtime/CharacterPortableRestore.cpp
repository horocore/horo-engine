#include "../../internal/CharacterRestoreInput.h"
#include "../movement/CharacterSlopeInternal.h"
#include "CharacterWorldInternal.h"
#include "Horo/Physics/PhysicsWorld.h"

namespace Horo::Character::Detail {
    namespace {
        using Candidate = Result<std::unique_ptr<CharacterWorld>>;

        Result<void> RestoreGround(CharacterMovementResult &movement, const CharacterGroundState &ground, const RestoredSupport &current,
                                   const CharacterPhysicsQueryContext &query) {
            const auto resolved = ResolveCharacterSupport(ground, current.resolution, query, movement.tick);
            if (resolved.HasError())
                return Result<void>::Failure(resolved.ErrorValue());
            if (current.surface.has_value() != ground.binding.surface.IsValid() ||
                (current.surface && current.surface->surface != ground.binding.surface))
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
            movement.grounded = true;
            movement.groundNormal = ground.normal;
            movement.groundSlopeDegrees = GroundSlopeDegrees(ground.normal, movement.up);
            movement.groundDistanceMeters = ground.distance;
            movement.groundBody = current.resolution.body;
            movement.groundShape = current.resolution.shape;
            if (ground.binding.child)
                movement.groundSubshape = Physics::PhysicsShapeSubresourceId::FromValue(ground.binding.child);
            movement.groundMaterial = current.material;
            movement.groundMaterialSource = current.materialSource;
            movement.groundSurface = current.surface;
            movement.groundSurfaceSource = current.surfaceSource;
            if (current.surface)
                movement.surfaceAvailability = CharacterSurfaceAvailability::Available;
            movement.groundPoint = current.point;
            movement.platformAttachment = resolved.Value();
            movement.platformAttached = movement.platformAttachment.has_value();
            return Result<void>::Success();
        }

        Result<void> RestoreLocomotion(CharacterControllerRecord &record, const CharacterControllerStateV1 &row,
                                       const CharacterRestoreTarget &target, const CharacterPhysicsQueryContext &query) {
            auto &snapshot = record.locomotion.emplace();
            snapshot.controller = target.handle;
            snapshot.tick = row.sourceTick;
            snapshot.stateRevision = row.movementRevision;
            snapshot.transform = record.publication;
            snapshot.capsule = record.capsule;
            snapshot.stance = row.stance;
            snapshot.selectors = record.descriptor.selectors;
            auto &movement = snapshot.movement;
            movement.controller = target.handle;
            movement.tick = row.sourceTick;
            movement.sequence = row.movementSequence;
            movement.finalPosition = row.position;
            movement.finalHeading = row.heading;
            movement.up = row.up;
            movement.achievedVelocityMetersPerSecond = row.velocity;
            movement.gravityVelocityMetersPerSecond = row.gravityVelocity;
            movement.collisions = row.collisions;
            movement.sliding = row.sliding;
            movement.groundingRevalidationRequired = row.revalidateGround;
            if (row.ground) {
                if (auto result = RestoreGround(movement, *row.ground, *target.support, query); result.HasError())
                    return result;
            }
            return ValidateCharacterLocomotionSnapshot(snapshot, record.descriptor);
        }

        Result<void> CheckPlacement(const CharacterControllerRecord &record, const CharacterPhysicsQueryContext &query) {
            const auto &descriptor = record.descriptor;
            const auto &pose = record.publication;
            const auto probe =
                query.overlap(query.context, {pose.controller, descriptor.sceneGeneration, descriptor.characterWorld,
                                              descriptor.physicsWorld, record.capsule, pose.position, pose.up, descriptor.collisionProfile,
                                              descriptor.queryChannel, 0, descriptor.selectors});
            if (probe.HasError())
                return Result<void>::Failure(probe.ErrorValue());
            if (probe.Value().overlapCount)
                return Result<void>::Failure(MakeError(CharacterErrors::OverlapRecoveryFailed));
            return Result<void>::Success();
        }

        Result<void> RestoreRow(CharacterControllerRecord &record, const CharacterControllerStateV1 &row,
                                const CharacterRestoreTarget &target, const CharacterPhysicsQueryContext &query) {
            if (record.spawned || row.ground.has_value() != target.support.has_value() || row.up != record.descriptor.up)
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
            if (row.stance == CharacterStance::Crouched) {
                if (!record.descriptor.crouchedCapsule)
                    return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
                record.capsule = *record.descriptor.crouchedCapsule;
            } else if (row.stance == CharacterStance::Custom) {
                record.capsule = {row.customRadius, row.customHalfHeight};
            }
            record.stance = row.stance;
            record.lastRootMotion = row.rootMotion;
            record.lastSequence = row.sequence;
            record.lastTeleportTick = row.teleportTick;
            record.stateRevision = row.movementRevision;
            record
                .publication = {target.handle,       row.sourceTick, row.revision,           row.position,
                                row.heading,         row.up,         row.ground.has_value(), row.ground && row.ground->platform.has_value(),
                                row.revalidateGround};
            if (auto valid = ValidateCharacterTransformPublication(record.publication, query.sceneGeneration, query.characterWorld);
                valid.HasError())
                return valid;
            if (auto clear = CheckPlacement(record, query); clear.HasError())
                return clear;
            record.spawned = true;
            if (!row.movementSequence)
                return Result<void>::Success();
            return RestoreLocomotion(record, row, target, query);
        }
    }  // namespace

    /** @copydoc CharacterSceneFixedAccess::PreparePortableRestore */
    Candidate CharacterSceneFixedAccess::PreparePortableRestore(std::unique_ptr<CharacterWorld> candidate, Physics::PhysicsWorld &physics,
                                                                const CharacterRestoreInput &input) {
        if (!candidate || candidate->State() != CharacterWorldState::Prepared)
            return Candidate::Failure(MakeError(CharacterErrors::InvalidState));
        auto &impl = *candidate->impl_;
        if (auto ready = RequirePlacementMutation(impl); ready.HasError())
            return Candidate::Failure(ready.ErrorValue());
        const auto publication = physics.PublishedTick();
        if (impl.descriptor.physicsWorld != physics.Identity() ||
            impl.descriptor.physicsSnapshotRevision != publication.publicationRevision ||
            impl.descriptor.originGeneration != input.expected.originRevision || input.expected.committedTick != publication.completedTick)
            return Candidate::Failure(MakeError(CharacterErrors::QuerySnapshotStale));
        if (impl.controllers.Statistics().active != input.targets.size() || input.targets.size() != input.roster.size())
            return Candidate::Failure(MakeError(CharacterErrors::DescriptorInvalid));
        const auto decoded = CharacterStateCodecV1::Decode(input.bytes, input.expected, input.roster, input.limits);
        if (decoded.HasError())
            return Candidate::Failure(decoded.ErrorValue());
        CharacterPhysicsQueryAdapter adapter(physics);
        const auto tick = input.expected.committedTick;
        const auto query = adapter.Context(QueryExpectations(impl, tick));
        for (std::size_t index = 0; index < input.targets.size(); ++index) {
            const auto &target = input.targets[index];
            auto record = impl.controllers.ResolveMutable(target.handle);
            if (record.HasError())
                return Candidate::Failure(record.ErrorValue());
            const auto &row = decoded.Value().controllers[index];
            if (auto restored = RestoreRow(*record.Value(), row, target, query); restored.HasError())
                return Candidate::Failure(restored.ErrorValue());
            impl.closedSequences[target.handle.slot.index] = row.sequence;
        }
        impl.published.completedTick = tick;
        impl.closedTick.store(tick);
        impl.completedTicks.store(tick);
        return Candidate::Success(std::move(candidate));
    }
}  // namespace Horo::Character::Detail
