#include "../../PhysicsWorldInternal.h"
#include "CharacterWorldInternal.h"
#include "Horo/Physics/CharacterStateProjection.h"
#include "Horo/Physics/PhysicsWorld.h"

#include <algorithm>
#include <iterator>

namespace Horo::Character::Detail {
    /** @brief Version-one, owner-local state. The query authority fences reset even when numeric identities repeat. */
    class CharacterCheckpoint final {
    public:
        static constexpr std::uint32_t Version = 1;
        std::uint32_t version{Version};
        CharacterWorldDescriptor owner;
        CharacterPublishedTick published;
        std::uint64_t lastAttempt{};
        std::uint64_t bytes{};
        std::weak_ptr<const void> runtime;
        Physics::PhysicsQueryEventCapability publication;
        std::vector<CharacterControllerRecord> roster;
        std::vector<CharacterQueuedMovement> commands;
    };

    namespace {
        using CaptureResult = Result<std::shared_ptr<const CharacterCheckpoint>>;
        using RestoreResult = Result<RestoredCharacterWorld>;

        /** @brief Validate both owner lanes before touching non-atomic solver or registry state. */
        Result<void> CheckJoinedOwners(const auto &impl, const auto &solver, const CancellationToken &lifetime) {
            if (auto ready = RequirePlacementMutation(impl); ready.HasError())
                return ready;
            if (solver.runtime->ownerThread != std::this_thread::get_id())
                return Result<void>::Failure(MakeError(Physics::PhysicsErrors::ThreadAffinityViolation));
            if (impl.state.load() != CharacterWorldState::Active || !solver.HasIdleSolver() ||
                impl.closedTick.load() != impl.published.completedTick)
                return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
            if (lifetime.IsCancellationRequested())
                return Result<void>::Failure(MakeError(Physics::PhysicsErrors::QueryCancelled));
            const auto &owner = impl.descriptor;
            if (solver.identity != owner.physicsWorld || solver.simulation.generation != owner.collisionFilterGeneration ||
                solver.querySceneGeneration != owner.sceneGeneration ||
                solver.publication.Snapshot().publicationRevision != owner.physicsSnapshotRevision)
                return Result<void>::Failure(MakeError(CharacterErrors::QuerySnapshotStale));
            return Result<void>::Success();
        }

        /** @brief In-process rollback alone requires reserved history storage. */
        Result<void> CheckOwners(const auto &impl, const auto &solver, const CancellationToken &lifetime) {
            if (auto joined = CheckJoinedOwners(impl, solver, lifetime); joined.HasError())
                return joined;
            if (!impl.settings.Values().history.Enabled())
                return Result<void>::Failure(MakeError(CharacterErrors::OperationUnsupported));
            return Result<void>::Success();
        }

        /** @brief Reclaim released slots and bound the combined payload of all live captures on this owner. */
        bool FitsHistory(auto &impl, std::uint64_t bytes) {
            const auto &budget = impl.settings.Values().history;
            std::erase_if(impl.checkpoints, [](const auto &entry) {
                return entry.expired();
            });
            if (impl.checkpoints.size() >= budget.maximumCheckpoints)
                return false;
            auto remaining = budget.maximumBytes;
            for (const auto &entry : impl.checkpoints)
                if (auto retained = entry.lock())
                    remaining -= retained->bytes;
            return bytes <= remaining;
        }

        /** @brief A predicted or removed movement base cannot be silently rebound to the current body. */
        enum class SupportValidation {
            ExactPublication,
            RevalidatePose
        };

        Result<void> ValidateSupport(const CharacterControllerRecord &record, const CharacterPhysicsQueryContext &query,
                                     SupportValidation mode = SupportValidation::ExactPublication) {
            if (!record.spawned || record.reservedTeleportTick)
                return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
            if (!record.locomotion)
                return Result<void>::Success();
            if (auto valid = ValidateCharacterLocomotionSnapshot(*record.locomotion, record.descriptor); valid.HasError())
                return valid;
            const auto &base = record.locomotion->movement.platformAttachment;
            if (!base)
                return Result<void>::Success();
            const auto live = query.platformBody(query.context, base->body, base->shape, query.physicsSnapshotRevision);
            if (live.HasError())
                return Result<void>::Failure(live.ErrorValue());
            if (!live.Value() || live.Value()->motion != base->motion || live.Value()->pose != base->sampledBodyPose ||
                !base->physicsSnapshotRevision || base->physicsSnapshotRevision > query.physicsSnapshotRevision ||
                (mode == SupportValidation::ExactPublication && base->physicsSnapshotRevision != query.physicsSnapshotRevision))
                return Result<void>::Failure(MakeError(CharacterErrors::QuerySnapshotStale));
            return Result<void>::Success();
        }

        /** @brief Change only Character identity. Physics references stay in the fenced source generation. */
        void Remap(CharacterControllerRecord &record, CharacterControllerHandle target) {
            record.descriptor.characterWorld = target.world;
            record.publication.controller = target;
            if (record.lastMovement)
                record.lastMovement->controller = target;
            if (record.locomotion) {
                record.locomotion->controller = target;
                record.locomotion->transform.controller = target;
                record.locomotion->movement.controller = target;
            }
        }
    }  // namespace

    /** @copydoc CharacterSceneFixedAccess::CaptureCheckpoint */
    CaptureResult CharacterSceneFixedAccess::CaptureCheckpoint(CharacterWorld &world, Physics::PhysicsWorld &physics,
                                                               const CancellationToken &lifetime) {
        auto &impl = *world.impl_;
        if (auto ready = CheckOwners(impl, *physics.impl_, lifetime); ready.HasError())
            return CaptureResult::Failure(ready.ErrorValue());
        const auto queueLock = impl.synchronization.LockCommands();
        const auto registryLock = impl.synchronization.LockRegistry();
        const auto publicationLock = impl.synchronization.LockPublication();
        const auto count = impl.controllers.Statistics().active;
        const auto &commands = impl.fastPath.Commands();
        // Revocation is monotonic. An entry can expire between counting and copying but cannot become live again.
        const auto authorized = [](const CharacterQueuedMovement &queued) {
            return !queued.revocation.IsCancellationRequested();
        };
        const auto retained = static_cast<std::size_t>(std::ranges::count_if(commands, authorized));
        const auto bytes =
            sizeof(CharacterCheckpoint) + count * sizeof(CharacterControllerRecord) + retained * sizeof(CharacterQueuedMovement);
        if (!count || !FitsHistory(impl, bytes))
            return CaptureResult::Failure(MakeError(CharacterErrors::CapacityExceeded));
        try {
            auto state = std::make_shared<CharacterCheckpoint>();
            state->owner = impl.descriptor;
            state->published = impl.published;
            state->lastAttempt = impl.lastSceneAttempt;
            state->bytes = bytes;
            state->runtime = physics.impl_->runtime;
            state->roster.reserve(count);
            CharacterPhysicsQueryAdapter adapter(physics);
            const auto query = adapter.Context(QueryExpectations(impl, impl.published.completedTick));
            for (std::uint32_t index = 0; index < impl.controllerGenerations.size(); ++index) {
                const CharacterControllerHandle handle{impl.descriptor.sceneGeneration,
                                                       impl.descriptor.identity,
                                                       {index, impl.controllerGenerations[index]}};
                const auto *record = impl.controllers.TryResolve(handle);
                if (!record)
                    continue;
                if (auto valid = ValidateSupport(*record, query); valid.HasError())
                    return CaptureResult::Failure(valid.ErrorValue());
                state->roster.push_back(*record);
            }
            if (state->roster.size() != count)
                return CaptureResult::Failure(MakeError(CharacterErrors::HandleStale));
            state->commands.reserve(retained);
            std::ranges::copy_if(commands, std::back_inserter(state->commands), authorized);
            if (lifetime.IsCancellationRequested())
                return CaptureResult::Failure(MakeError(Physics::PhysicsErrors::QueryCancelled));
            auto capability = physics.IssueQueryEventCapability();
            if (capability.HasError())
                return CaptureResult::Failure(capability.ErrorValue());
            state->publication = std::move(capability).Value();
            impl.checkpoints.push_back(state);
            return CaptureResult::Success(std::move(state));
        } catch (const std::bad_alloc &) {
            return CaptureResult::Failure(MakeError(CharacterErrors::CapacityExceeded));
        }
    }

    /** @copydoc CharacterSceneFixedAccess::RestoreCheckpoint */
    RestoreResult CharacterSceneFixedAccess::RestoreCheckpoint(const CharacterWorld &source, Physics::PhysicsWorld &physics,
                                                               const CharacterCheckpoint &checkpoint, const CancellationToken &lifetime) {
        const auto &impl = *source.impl_;
        if (auto ready = CheckOwners(impl, *physics.impl_, lifetime); ready.HasError())
            return RestoreResult::Failure(ready.ErrorValue());
        const auto &owner = checkpoint.owner;
        if (checkpoint.version != CharacterCheckpoint::Version || owner != impl.descriptor ||
            checkpoint.runtime.lock() != physics.impl_->runtime)
            return RestoreResult::Failure(MakeError(CharacterErrors::CapabilityStale));
        if (auto valid = checkpoint.publication.ValidateQueryPublication(owner.sceneGeneration, physics.PublishedTick().completedTick,
                                                                         owner.physicsSnapshotRevision);
            valid.HasError())
            return RestoreResult::Failure(valid.ErrorValue());
        auto prepared = CharacterWorld::Prepare({owner.sceneGeneration, owner.physicsWorld, owner.collisionFilterGeneration,
                                                 owner.originGeneration, owner.physicsSnapshotRevision},
                                                impl.settings, impl.surfaces);
        if (prepared.HasError())
            return RestoreResult::Failure(prepared.ErrorValue());
        RestoredCharacterWorld result{std::move(prepared).Value(), {}};
        auto &target = *result.world->impl_;
        CharacterPhysicsQueryAdapter adapter(physics);
        const auto query = adapter.Context(QueryExpectations(impl, checkpoint.published.completedTick));
        try {
            const auto registryLock = impl.synchronization.LockRegistry();
            if (impl.controllers.Statistics().active != checkpoint.roster.size())
                return RestoreResult::Failure(MakeError(CharacterErrors::HandleStale));
            result.controllers.reserve(checkpoint.roster.size());
            for (const auto &record : checkpoint.roster) {
                if (lifetime.IsCancellationRequested())
                    return RestoreResult::Failure(MakeError(Physics::PhysicsErrors::QueryCancelled));
                const auto handle = record.publication.controller;
                if (!impl.controllers.TryResolve(handle))
                    return RestoreResult::Failure(MakeError(CharacterErrors::HandleStale));
                auto descriptor = record.descriptor;
                descriptor.characterWorld = target.descriptor.identity;
                auto added = result.world->CreateController(descriptor);
                if (added.HasError())
                    return RestoreResult::Failure(added.ErrorValue());
                auto &copy = *target.controllers.ResolveMutable(added.Value()).Value();
                copy = record;
                Remap(copy, added.Value());
                if (auto valid = ValidateSupport(copy, query); valid.HasError())
                    return RestoreResult::Failure(valid.ErrorValue());
                target.closedSequences[added.Value().slot.index] = record.lastSequence;
                result.controllers.emplace_back(handle, added.Value());
            }
        } catch (const std::bad_alloc &) {
            return RestoreResult::Failure(MakeError(CharacterErrors::CapacityExceeded));
        }
        target.published = checkpoint.published;
        target.closedTick.store(checkpoint.published.completedTick);
        target.completedTicks.store(checkpoint.published.completedTick);
        target.lastSceneAttempt = checkpoint.lastAttempt;
        if (auto active = result.world->Activate(); active.HasError())
            return RestoreResult::Failure(active.ErrorValue());
        for (auto queued : checkpoint.commands) {
            if (queued.revocation.IsCancellationRequested())
                continue;
            const auto entry = std::ranges::lower_bound(result.controllers, queued.request.controller, {},
                                                        &decltype(result.controllers)::value_type::first);
            if (entry == result.controllers.end() || entry->first != queued.request.controller)
                return RestoreResult::Failure(MakeError(CharacterErrors::HandleStale));
            queued.request.controller = entry->second;
            auto admitted = result.world->QueueScopedMovementCommand(queued.request, queued.revocation);
            if (admitted.HasError())
                return RestoreResult::Failure(admitted.ErrorValue());
            if (admitted.Value().status != CharacterCommandAdmissionStatus::Deferred)
                return RestoreResult::Failure(MakeError(CharacterErrors::CapacityExceeded));
        }
        if (lifetime.IsCancellationRequested())
            return RestoreResult::Failure(MakeError(Physics::PhysicsErrors::QueryCancelled));
        return RestoreResult::Success(std::move(result));
    }
}  // namespace Horo::Character::Detail

namespace Horo::Character {
    namespace {
        using Payload = Result<std::vector<std::byte>>;
        using Ground = Result<CharacterGroundState>;

        Ground ProjectSupport(const CharacterMovementResult &movement, const CharacterStateSource &source) {
            if (!source.shape || !source.shape->id || source.shape->shape != movement.groundShape ||
                source.body.has_value() != movement.groundBody.has_value())
                return Ground::Failure(MakeError(CharacterErrors::HandleStale));
            CharacterGroundState ground;
            ground.binding.shape = source.shape->id;
            if (source.body) {
                if (!source.body->id || source.body->body != *movement.groundBody)
                    return Ground::Failure(MakeError(CharacterErrors::HandleStale));
                ground.binding.body = source.body->id;
            }
            if (movement.groundSubshape)
                ground.binding.child = movement.groundSubshape->Value();
            if (movement.groundSurface)
                ground.binding.surface = movement.groundSurface->surface;
            ground.normal = movement.groundNormal;
            ground.distance = movement.groundDistanceMeters;
            if (const auto &base = movement.platformAttachment)
                ground.platform = CharacterPlatformState{base->localContactPoint, base->localContactNormal, base->localRoot,
                                                         base->sampledBodyPose, base->motion};
            return Ground::Success(std::move(ground));
        }

        Result<CharacterControllerStateV1> ProjectRow(const Detail::CharacterControllerRecord &record, const CharacterStateSource &source) {
            using Row = Result<CharacterControllerStateV1>;
            const auto &pose = record.publication;
            CharacterControllerStateV1 result{.binding = source.binding,
                                              .sourceTick = pose.sourceTick,
                                              .revision = pose.publicationRevision,
                                              .movementRevision = record.stateRevision,
                                              .sequence = record.lastSequence,
                                              .teleportTick = record.lastTeleportTick,
                                              .rootMotion = record.lastRootMotion,
                                              .position = pose.position,
                                              .heading = pose.heading,
                                              .up = pose.up,
                                              .stance = record.stance,
                                              .revalidateGround = pose.groundingRevalidationRequired};
            if (result.stance == CharacterStance::Custom) {
                result.customRadius = record.capsule.radiusMeters;
                result.customHalfHeight = record.capsule.cylindricalHalfHeightMeters;
            }
            if (record.locomotion) {
                const auto &movement = record.locomotion->movement;
                result.movementSequence = movement.sequence;
                result.velocity = movement.achievedVelocityMetersPerSecond;
                result.gravityVelocity = movement.gravityVelocityMetersPerSecond;
                result.sliding = movement.sliding;
                result.collisions = movement.collisions;
                if (movement.grounded) {
                    auto support = ProjectSupport(movement, source);
                    if (support.HasError())
                        return Row::Failure(support.ErrorValue());
                    result.ground = std::move(support).Value();
                }
            }
            if (!result.ground && (source.body || source.shape))
                return Row::Failure(MakeError(CharacterErrors::HandleStale));
            return Row::Success(std::move(result));
        }

    }  // namespace

    /** @copydoc Detail::CharacterSceneFixedAccess::ProjectPortable */
    Result<void> Detail::CharacterSceneFixedAccess::ProjectPortable(CharacterWorld &world, Physics::PhysicsWorld &physics,
                                                                    std::span<const CharacterStateSource> roster,
                                                                    CanonicalCharacterStateV1 &output) {
        auto &impl = *world.impl_;
        if (auto ready = CheckJoinedOwners(impl, *physics.impl_, {}); ready.HasError())
            return ready;
        const auto &cut = output.header;
        if (physics.PublishedTick().completedTick != cut.committedTick || impl.published.completedTick != cut.committedTick ||
            impl.descriptor.originGeneration != cut.originRevision)
            return Result<void>::Failure(MakeError(CharacterErrors::QuerySnapshotStale));
        if (!output.controllers.empty() || roster.empty() || roster.size() > CharacterStateLimits::MaximumControllers)
            return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
        const auto queueLock = impl.synchronization.LockCommands();
        const auto registryLock = impl.synchronization.LockRegistry();
        const auto publicationLock = impl.synchronization.LockPublication();
        if (roster.size() != impl.controllers.Statistics().active)
            return Result<void>::Failure(MakeError(CharacterErrors::QuerySnapshotStale));
        CharacterPhysicsQueryAdapter adapter(physics);
        const auto query = adapter.Context(QueryExpectations(impl, cut.committedTick));
        std::vector<std::uint8_t> used(impl.controllerGenerations.size());
        output.controllers.reserve(roster.size());
        for (const auto &source : roster) {
            const auto *record = impl.controllers.TryResolve(source.controller);
            if (!record || record->publication.controller != source.controller)
                return Result<void>::Failure(MakeError(CharacterErrors::HandleStale));
            auto &seen = used[source.controller.slot.index];
            if (seen)
                return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));
            seen = 1;
            if (auto valid = ValidateSupport(*record, query, SupportValidation::RevalidatePose); valid.HasError())
                return valid;
            auto row = ProjectRow(*record, source);
            if (row.HasError())
                return Result<void>::Failure(std::move(row).ErrorValue());
            output.controllers.push_back(std::move(row).Value());
        }
        return Result<void>::Success();
    }

    /** @copydoc CaptureCharacterState */
    Payload CaptureCharacterState(CharacterWorld &world, Physics::PhysicsWorld &physics, const CharacterCheckpointHeaderV1 &cut,
                                  std::span<const CharacterStateSource> roster, CharacterStateLimits limits) {
        if (roster.size() > std::min(limits.controllers, CharacterStateLimits::MaximumControllers))
            return Payload::Failure(MakeError(CharacterErrors::CapacityExceeded));
        try {
            CanonicalCharacterStateV1 result{cut, {}};
            if (auto projected = Detail::CharacterSceneFixedAccess::ProjectPortable(world, physics, roster, result); projected.HasError())
                return Payload::Failure(std::move(projected).ErrorValue());
            return CharacterStateCodecV1::Encode(result, limits);
        } catch (const std::bad_alloc &) {
            return Payload::Failure(MakeError(CharacterErrors::CapacityExceeded));
        }
    }
}  // namespace Horo::Character
