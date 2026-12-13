#include "../movement/CharacterWorldPlacementInternal.h"
#include "../query/CharacterSurfaceInternal.h"

#include <cmath>

namespace Horo::Character {
    Result<std::unique_ptr<CharacterWorld>> CharacterWorld::Prepare(const CharacterWorldPreparationDescriptor &descriptor,
                                                                    const CharacterWorldSettings &settings,
                                                                    const Physics::PhysicsSurfaceWorldBinding &surfaces) {
        if (const auto valid = Physics::ValidatePhysicsSurfaceWorldBinding(surfaces); valid.HasError())
            return Result<std::unique_ptr<CharacterWorld>>::Failure(valid.ErrorValue());
        const auto completed = Detail::CompleteWorldDescriptor(descriptor);
        if (completed.HasError())
            return Result<std::unique_ptr<CharacterWorld>>::Failure(completed.ErrorValue());
        const CharacterWorldDescriptor owner = completed.Value();

        try {
            Detail::CharacterControllerRegistry<Detail::CharacterControllerRecord>
                registry{owner.sceneGeneration, owner.identity, {.maximumSlots = settings.Values().capacities.maximumControllers}};
            auto impl = std::make_unique<Impl>(owner, settings, std::move(registry), surfaces);
            return Result<std::unique_ptr<CharacterWorld>>::Success(std::unique_ptr<CharacterWorld>{
                new CharacterWorld(std::move(impl))});  // NOSONAR: make_unique cannot access this private constructor.
        } catch (const std::bad_alloc &) {
            return Result<std::unique_ptr<CharacterWorld>>::Failure(
                MakeError(CharacterErrors::CapacityExceeded, "Unable to allocate Character world ownership state."));
        }
    }

    /** @copydoc CharacterWorld::CharacterWorld */
    CharacterWorld::CharacterWorld(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}

    /** @copydoc CharacterWorld::~CharacterWorld */
    CharacterWorld::~CharacterWorld() {
        Shutdown();
    }

    /** @copydoc CharacterWorld::Activate */
    Result<void> CharacterWorld::Activate() {
        if (const auto owner = Detail::RequireOwnerThread(impl_->ownerThread); owner.HasError())
            return owner;
        if (impl_->state.load() != CharacterWorldState::Prepared)
            return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
        impl_->state.store(CharacterWorldState::Active);
        impl_->acceptingCommands.store(true);
        return Result<void>::Success();
    }

    namespace {
        /** @brief Only absolute positions move. The sampled body frame must still reconstruct the local contact and root. */
        void TranslatePublication(Detail::CharacterControllerRecord &record, Math::Vec3 delta) noexcept {
            record.publication.position = record.publication.position - delta;
            if (!record.locomotion)
                return;
            auto &snapshot = *record.locomotion;
            auto &movement = snapshot.movement;
            snapshot.transform.position = record.publication.position;
            movement.finalPosition = record.publication.position;
            if (movement.grounded)
                movement.groundPoint = movement.groundPoint - delta;
            for (auto &contact : std::span{movement.contacts}.first(movement.contactCount))
                contact.point = contact.point - delta;
            if (movement.platformAttachment) {
                auto &pose = movement.platformAttachment->sampledBodyPose;
                pose.translation = pose.translation - delta;
            }
        }

        /** @brief Validate one bounded copy so a late invalid root cannot partially shift earlier slots. */
        Result<void> CheckTranslatedPublication(Detail::CharacterControllerRecord candidate, Math::Vec3 delta) {
            if (!candidate.spawned || candidate.reservedTeleportTick)
                return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
            TranslatePublication(candidate, delta);
            if (auto valid = Detail::ValidatePlacementPosition(candidate.publication.position); valid.HasError())
                return valid;
            if (candidate.locomotion)
                return ValidateCharacterLocomotionSnapshot(*candidate.locomotion, candidate.descriptor);
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc Detail::CharacterSceneFixedAccess::Rebase */
    Result<void> Detail::CharacterSceneFixedAccess::Rebase(CharacterWorld &world, CharacterWorldDescriptor expected,
                                                           CharacterPublishedTick publication, Math::Vec3 delta, std::uint64_t origin,
                                                           std::uint64_t revision) {
        auto &impl = *world.impl_;
        if (auto ready = RequirePlacementMutation(impl); ready.HasError())
            return ready;
        if (impl.state.load() != CharacterWorldState::Active)
            return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
        if (!Math::IsFinite(delta))
            return Result<void>::Failure(MakeError(CharacterErrors::PlacementInvalid));
        const auto queueLock = impl.synchronization.LockCommands();
        const auto registryLock = impl.synchronization.LockRegistry();
        const auto publicationLock = impl.synchronization.LockPublication();
        if (expected != impl.descriptor || publication != impl.published || origin <= expected.originGeneration ||
            revision <= expected.physicsSnapshotRevision)
            return Result<void>::Failure(MakeError(CharacterErrors::QuerySnapshotStale));
        if (impl.pendingCommands.load() != 0)
            return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
        const auto handle = [&](std::uint32_t slot) {
            return CharacterControllerHandle{expected.sceneGeneration, expected.identity, {slot, impl.controllerGenerations[slot]}};
        };
        for (std::uint32_t slot = 0; slot < impl.controllerGenerations.size(); ++slot) {
            if (const auto *record = impl.controllers.TryResolve(handle(slot))) {
                if (auto valid = CheckTranslatedPublication(*record, delta); valid.HasError())
                    return valid;
            }
        }

        // All records are pinned under the same registry lock through this infallible pass.
        for (std::uint32_t slot = 0; slot < impl.controllerGenerations.size(); ++slot) {
            const auto controller = handle(slot);
            if (impl.controllers.TryResolve(controller))
                TranslatePublication(*impl.controllers.ResolveMutable(controller).Value(), delta);
        }
        impl.debug.RebaseCommitted(delta);
        impl.fastPath.RebasePublishedContacts(delta);
        impl.descriptor.originGeneration = origin;
        impl.descriptor.physicsSnapshotRevision = revision;
        return Result<void>::Success();
    }

    /** @copydoc CharacterWorld::RefreshPhysicsSnapshot */
    Result<void> CharacterWorld::RefreshPhysicsSnapshot(const Physics::PhysicsWorldId world, const std::uint64_t revision) {
        if (const auto ready = Detail::RequirePlacementMutation(*impl_); ready.HasError())
            return ready;
        if (world != impl_->descriptor.physicsWorld)
            return Result<void>::Failure(MakeError(CharacterErrors::HandleWorldMismatch));
        if (revision == 0 || revision < impl_->descriptor.physicsSnapshotRevision)
            return Result<void>::Failure(MakeError(CharacterErrors::QuerySnapshotStale));
        impl_->descriptor.physicsSnapshotRevision = revision;
        return Result<void>::Success();
    }

    /** @copydoc CharacterWorld::CreateController */
    Result<CharacterControllerHandle> CharacterWorld::CreateController(const CharacterControllerDescriptor &descriptor) {
        if (const auto owner = Detail::RequireOwnerThread(impl_->ownerThread); owner.HasError())
            return Result<CharacterControllerHandle>::Failure(
                MakeError(CharacterErrors::InvalidState, "Controller creation requires prepared owner-thread mutation."));
        if (impl_->state.load() != CharacterWorldState::Prepared)
            return Result<CharacterControllerHandle>::Failure(MakeError(CharacterErrors::InvalidState));
        auto candidate = descriptor;
        if (!candidate.defaultSurface)
            candidate.defaultSurface = impl_->surfaces.defaultSurface;
        if (const auto semantic = Detail::ValidateCharacterSemanticDefault(impl_->surfaces, candidate.defaultSurface); semantic.HasError())
            return Result<CharacterControllerHandle>::Failure(semantic.ErrorValue());
        if (const auto valid = ValidateCharacterControllerDescriptor(candidate); valid.HasError())
            return Result<CharacterControllerHandle>::Failure(valid.ErrorValue());
        if (const std::array ownerMatches{candidate.sceneGeneration == impl_->descriptor.sceneGeneration,
                                          candidate.characterWorld == impl_->descriptor.identity,
                                          candidate.physicsWorld == impl_->descriptor.physicsWorld};
            !std::ranges::all_of(ownerMatches, std::identity{})) {
            return Result<CharacterControllerHandle>::Failure(MakeError(CharacterErrors::HandleWorldMismatch));
        }
        if (candidate.maximumContacts > impl_->settings.Values().work.maximumContactsPerMovement)
            return Result<CharacterControllerHandle>::Failure(
                MakeError(CharacterErrors::CapacityExceeded, "Controller contact capacity exceeds the Character world work budget."));
        const auto registryLock = impl_->synchronization.LockRegistry();
        auto acquired =
            impl_->controllers.Acquire(Detail::CharacterControllerRecord{.descriptor = candidate, .capsule = candidate.capsule});
        if (acquired.HasValue()) {
            const CharacterControllerHandle handle = acquired.Value();
            impl_->controllerGenerations[handle.slot.index] = handle.slot.generation;
            impl_->closedSequences[handle.slot.index] = 0;
            auto record = impl_->controllers.ResolveMutable(handle);
            if (record.HasError())
                return Result<CharacterControllerHandle>::Failure(record.ErrorValue());
            const auto publicationLock = impl_->synchronization.LockPublication();
            record.Value()->publication.controller = handle;
            record.Value()->publication.position = descriptor.collisionRootPosition;
            record.Value()->publication.up = descriptor.up;
        }
        return acquired;
    }

    /** @copydoc CharacterWorld::SpawnController */
    Result<CharacterPlacementResult> CharacterWorld::SpawnController(const CharacterControllerHandle &handle,
                                                                     const CharacterPhysicsQueryContext &query) {
        return SpawnControllerWithHeading(handle, query, Math::Quaternion::Identity());
    }

    /** @copydoc CharacterWorld::SpawnControllerWithHeading */
    Result<CharacterPlacementResult> CharacterWorld::SpawnControllerWithHeading(const CharacterControllerHandle &handle,
                                                                                const CharacterPhysicsQueryContext &query,
                                                                                const Math::Quaternion heading) {
        if (const double norm = static_cast<double>(heading.x) * heading.x + static_cast<double>(heading.y) * heading.y +
                                static_cast<double>(heading.z) * heading.z + static_cast<double>(heading.w) * heading.w;
            !Math::IsFinite(heading) || std::abs(norm - 1.0) > CharacterUnitSquaredNormTolerance)
            return Result<CharacterPlacementResult>::Failure(
                MakeError(CharacterErrors::DescriptorInvalid, "Initial heading must be unit length."));
        if (const auto ready = Detail::RequirePlacementMutation(*impl_); ready.HasError())
            return Result<CharacterPlacementResult>::Failure(ready.ErrorValue());

        Detail::PlacementOperationGuard guard{*impl_};
        CharacterControllerDescriptor descriptor;
        {
            const auto registryLock = impl_->synchronization.LockRegistry();
            const auto record = impl_->controllers.Resolve(handle);
            if (record.HasError())
                return Result<CharacterPlacementResult>::Failure(record.ErrorValue());
            if (record.Value()->spawned)
                return Result<CharacterPlacementResult>::Failure(
                    MakeError(CharacterErrors::InvalidState, "A Character controller can only be spawned once."));
            descriptor = record.Value()->descriptor;
        }
        const auto sourceTick = impl_->closedTick.load();
        impl_->debug.Begin(handle, true);
        const auto recovery =
            Detail::RecoverSpawnPosition(*impl_, handle, descriptor, query, sourceTick, descriptor.collisionRootPosition, guard.entryState);
        if (recovery.HasError())
            return Result<CharacterPlacementResult>::Failure(recovery.ErrorValue());
        return Detail::PublishPlacement(guard, handle, CharacterPlacementOperation::Spawn, sourceTick, recovery.Value().position, heading,
                                        recovery.Value().iterations);
    }

    /** @copydoc CharacterWorld::DestroyController */
    Result<void> CharacterWorld::DestroyController(const CharacterControllerHandle &handle) {
        if (const auto owner = Detail::RequireOwnerThread(impl_->ownerThread); owner.HasError())
            return Result<void>::Failure(
                MakeError(CharacterErrors::InvalidState, "Controller destruction requires prepared owner-thread mutation."));
        if (impl_->state.load() != CharacterWorldState::Prepared)
            return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
        const auto registryLock = impl_->synchronization.LockRegistry();
        return impl_->controllers.Remove(handle);
    }

    /** @copydoc CharacterWorld::TeleportController */
    Result<CharacterPlacementResult> CharacterWorld::TeleportController(const CharacterTeleportRequest &request,
                                                                        const CharacterPhysicsQueryContext &query) {
        if (const auto ready = Detail::RequirePlacementMutation(*impl_); ready.HasError())
            return Result<CharacterPlacementResult>::Failure(ready.ErrorValue());
        if (const auto valid = ValidateCharacterTeleportRequest(request, impl_->descriptor.sceneGeneration, impl_->descriptor.identity);
            valid.HasError())
            return Result<CharacterPlacementResult>::Failure(valid.ErrorValue());
        Detail::PlacementOperationGuard guard{*impl_};
        const auto descriptor = Detail::ReserveTeleport(*impl_, request);
        if (descriptor.HasError())
            return Result<CharacterPlacementResult>::Failure(descriptor.ErrorValue());
        impl_->debug.Begin(request.controller, true);
        if (const auto valid = Detail::ValidateTeleportClearance(*impl_, request.controller, descriptor.Value(), query, request.tick,
                                                                 request.targetPosition, guard.entryState);
            valid.HasError()) {
            Detail::ReleaseTeleportReservation(*impl_, request.controller, request.tick);
            return Result<CharacterPlacementResult>::Failure(valid.ErrorValue());
        }
        const auto displacement = Detail::CurrentControllerPosition(*impl_, request.controller);
        if (displacement.HasError()) {
            Detail::ReleaseTeleportReservation(*impl_, request.controller, request.tick);
            return Result<CharacterPlacementResult>::Failure(displacement.ErrorValue());
        }
        if (const auto valid = Detail::ValidatePlacementDisplacement(displacement.Value(), request.targetPosition,
                                                                     impl_->settings.Values().work.maximumDisplacementMetersPerTick);
            valid.HasError()) {
            Detail::ReleaseTeleportReservation(*impl_, request.controller, request.tick);
            return Result<CharacterPlacementResult>::Failure(valid.ErrorValue());
        }
        const auto published = Detail::PublishPlacement(guard, request.controller, CharacterPlacementOperation::Teleport, request.tick,
                                                        request.targetPosition, request.targetHeading, 0);
        if (published.HasError())
            Detail::ReleaseTeleportReservation(*impl_, request.controller, request.tick);
        return published;
    }

    /** @copydoc CharacterWorld::ControllerDescriptor */
    Result<CharacterControllerDescriptor> CharacterWorld::ControllerDescriptor(const CharacterControllerHandle &handle) const {
        const auto registryLock = impl_->synchronization.LockRegistry();
        if (impl_->state.load() == CharacterWorldState::Destroyed)
            return Result<CharacterControllerDescriptor>::Failure(MakeError(CharacterErrors::InvalidState));
        const auto record = impl_->controllers.Resolve(handle);
        if (record.HasError())
            return Result<CharacterControllerDescriptor>::Failure(record.ErrorValue());
        return Result<CharacterControllerDescriptor>::Success(record.Value()->descriptor);
    }

    /** @copydoc CharacterWorld::ControllerTransform */
    Result<CharacterTransformPublication> CharacterWorld::ControllerTransform(const CharacterControllerHandle &handle) const {
        const auto registryLock = impl_->synchronization.LockRegistry();
        if (impl_->state.load() == CharacterWorldState::Destroyed)
            return Result<CharacterTransformPublication>::Failure(MakeError(CharacterErrors::InvalidState));
        const auto record = impl_->controllers.Resolve(handle);
        if (record.HasError())
            return Result<CharacterTransformPublication>::Failure(record.ErrorValue());
        if (!record.Value()->spawned)
            return Result<CharacterTransformPublication>::Failure(
                MakeError(CharacterErrors::InvalidState, "The controller has no published spawn transform."));
        const auto publicationLock = impl_->synchronization.LockPublication();
        return Result<CharacterTransformPublication>::Success(record.Value()->publication);
    }

    /** @copydoc CharacterWorld::ControllerLocomotionSnapshot */
    Result<CharacterLocomotionSnapshot> CharacterWorld::ControllerLocomotionSnapshot(const CharacterControllerHandle &handle) const {
        const auto registryLock = impl_->synchronization.LockRegistry();
        if (impl_->state.load() == CharacterWorldState::Destroyed)
            return Result<CharacterLocomotionSnapshot>::Failure(MakeError(CharacterErrors::InvalidState));
        const auto record = impl_->controllers.Resolve(handle);
        if (record.HasError())
            return Result<CharacterLocomotionSnapshot>::Failure(record.ErrorValue());
        const auto publicationLock = impl_->synchronization.LockPublication();
        if (!record.Value()->spawned || !record.Value()->locomotion.has_value())
            return Result<CharacterLocomotionSnapshot>::Failure(
                MakeError(CharacterErrors::InvalidState, "The controller has no committed locomotion snapshot."));
        return Result<CharacterLocomotionSnapshot>::Success(*record.Value()->locomotion);
    }

    void CharacterWorld::Shutdown() noexcept {
        if (impl_->ownerThread != std::this_thread::get_id())
            return;
        if (impl_->state.load() == CharacterWorldState::Destroyed)
            return;
        impl_->acceptingCommands.store(false);
        impl_->capabilities.Retire();
        {
            const auto queueLock = impl_->synchronization.LockCommands();
            impl_->fastPath.ResetAll();
            impl_->pendingCommands.store(0);
        }
        if (impl_->stagedSceneTick) {
            impl_->stagedSceneTick.reset();
            impl_->frozenSceneTick.store(0);
            impl_->ticking.store(false);
        }
        if (impl_->placementActive || impl_->ticking.load()) {
            impl_->shutdownRequested = true;
            impl_->state.store(CharacterWorldState::Destroyed);
            return;
        }
        const auto registryLock = impl_->synchronization.LockRegistry();
        impl_->controllers.Drain();
        impl_->state.store(CharacterWorldState::Destroyed);
    }

    /** @copydoc CharacterWorld::State */
    CharacterWorldState CharacterWorld::State() const noexcept {
        return impl_->state.load();
    }

    /** @copydoc CharacterWorld::Descriptor */
    const CharacterWorldDescriptor &CharacterWorld::Descriptor() const noexcept {
        return impl_->descriptor;
    }

    /** @copydoc CharacterWorld::Settings */
    const CharacterWorldSettings &CharacterWorld::Settings() const noexcept {
        return impl_->settings;
    }

    /** @copydoc CharacterWorld::ActiveControllerCount */
    std::size_t CharacterWorld::ActiveControllerCount() const noexcept {
        const auto registryLock = impl_->synchronization.LockRegistry();
        return impl_->controllers.Statistics().active;
    }

    /** @copydoc CharacterWorld::ControllerCapacity */
    std::size_t CharacterWorld::ControllerCapacity() const noexcept {
        const auto registryLock = impl_->synchronization.LockRegistry();
        return impl_->controllers.Statistics().capacity;
    }
}  // namespace Horo::Character
