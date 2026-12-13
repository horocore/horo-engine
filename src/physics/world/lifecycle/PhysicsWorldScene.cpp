#include "../../PhysicsWorldInternal.h"
#include "../../internal/PhysicsStaticTileExecution.h"
#include "../../state/construction/plans/PhysicsStateConstructionPlans.h"
#include "../settings/PhysicsWorldBindingValidation.h"
#include "Horo/Physics/PhysicsBodyDynamics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <new>

namespace Horo::Physics {
    /** @brief Pins detached native admission while borrowing a world that invalidates it before teardown. */
    struct PhysicsSceneBodyPreparation::Impl final {
        Impl(PhysicsWorld::Impl &worldOwner, Detail::CanonicalSceneBodyBatch batch)
            : owner(&worldOwner), batch(std::move(batch)), identity(worldOwner.identity),
              revision(worldOwner.publication.Snapshot().publicationRevision), thread(worldOwner.runtime->ownerThread) {}

        PhysicsWorld::Impl *owner;
        Detail::CanonicalSceneBodyBatch batch;
        PhysicsWorldId identity;
        std::uint64_t revision;
        std::thread::id thread;
    };

    /** @copydoc PhysicsSceneBodyPreparation::PhysicsSceneBodyPreparation */
    PhysicsSceneBodyPreparation::PhysicsSceneBodyPreparation(ConstructionKey, std::unique_ptr<Impl> impl) noexcept
        : impl_(std::move(impl)) {}

    PhysicsSceneBodyPreparation::~PhysicsSceneBodyPreparation() = default;

    /** @copydoc PhysicsSceneBodyPreparation::Handles */
    std::span<const BodyHandle> PhysicsSceneBodyPreparation::Handles() const noexcept {
        return impl_->batch.Handles();
    }

    /** @copydoc PhysicsSceneBodyPreparation::Shapes */
    std::span<const ShapeHandle> PhysicsSceneBodyPreparation::Shapes() const noexcept {
        return impl_->batch.Shapes();
    }

    /** @copydoc PhysicsSceneBodyPreparation::Constraints */
    std::span<const ConstraintHandle> PhysicsSceneBodyPreparation::Constraints() const noexcept {
        return impl_->batch.Constraints();
    }

    /** @copydoc PhysicsSceneBodyPreparation::RetiredConstraints */
    std::span<const ConstraintHandle> PhysicsSceneBodyPreparation::RetiredConstraints() const noexcept {
        return impl_->batch.RetiredConstraints();
    }

    /** @copydoc PhysicsSceneBodyPreparation::PrepareRetirement */
    Result<void> PhysicsSceneBodyPreparation::PrepareRetirement(const std::span<const BodyHandle> bodies,
                                                                const std::span<const ShapeHandle> shapes,
                                                                const std::span<const ConstraintHandle> constraints) const {
        if (const auto valid = ValidatePublication(); valid.HasError())
            return valid;
        try {
            return impl_->batch.PrepareRetirement(bodies, shapes, constraints);
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
        }
    }

    /** @copydoc PhysicsSceneBodyPreparation::PrepareConstraints */
    Result<void> PhysicsSceneBodyPreparation::PrepareConstraints(const std::span<const PhysicsConstraintDescriptor> descriptors) const {
        if (const auto valid = ValidatePublication(); valid.HasError())
            return valid;
        try {
            return impl_->batch.PrepareConstraints(descriptors);
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
        }
    }

    /** @copydoc PhysicsSceneBodyPreparation::ValidatePublication */
    Result<void> PhysicsSceneBodyPreparation::ValidatePublication() const {
        if (std::this_thread::get_id() != impl_->thread)
            return Result<void>::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        // Native teardown cancels the batch before deleting owner: never dereference a stale borrowed owner.
        if (auto pending = impl_->batch.ValidatePublication(); pending.HasError())
            return pending;
        if (const auto &owner = *impl_->owner; owner.identity != impl_->identity || owner.state != PhysicsWorldState::ActiveSolver ||
                                               owner.stepping || owner.runtime->state != PhysicsRuntimeState::Ready ||
                                               owner.publication.Snapshot().publicationRevision != impl_->revision)
            return Result<void>::Failure(MakeError(PhysicsErrors::InvalidState));
        return Result<void>::Success();
    }

    /** @copydoc PhysicsSceneBodyPreparation::Publish */
    void PhysicsSceneBodyPreparation::Publish() noexcept {
        if (std::this_thread::get_id() == impl_->thread && impl_->batch.Publish())
            impl_->owner->InvalidateQueryEventPublication();
    }

    namespace {
        /** @brief Mesh triangles and solid grid cells have exactly one authored material and no additional pose. */
        bool MatchesTileCollider(const PhysicsSceneColliderBinding &collider, PhysicsShapeSubresourceId subshape,
                                 PhysicsMaterialSlotId material) noexcept {
            return collider.subshape == subshape && collider.localPose == PhysicsPose{} && collider.materials.size() == 1 &&
                   collider.materials.front().slot == material;
        }

        /** @brief Validate the transformed point against the same hard bounds as body admission. */
        bool FitsTilePoint(const PhysicsPose &pose, Math::Vec3 point, float extent) noexcept {
            return Detail::FitsWorldOrigin(pose.translation + pose.rotation.Rotate(point), extent);
        }

        /** @brief Validate one authored triangle binding per source face before native allocation. */
        Result<void> ValidateTileMesh(const Detail::StaticTilePayload &payload, const LoadedPhysicsTriangleMesh &mesh, float extent) {
            if (mesh.triangles.size() > Detail::MaximumStaticTileTriangles || mesh.vertices.size() > 3 * Detail::MaximumStaticTileTriangles)
                return Result<void>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
            if (mesh.triangles.empty() || mesh.triangles.size() != payload.collision.colliders.size())
                return Result<void>::Failure(MakeError(PhysicsErrors::DescriptorInvalid));
            for (std::size_t index = 0; index < mesh.triangles.size(); ++index) {
                const auto &triangle = mesh.triangles[index];
                if (!MatchesTileCollider(payload.collision.colliders[index], triangle.subshape, triangle.materialSlot))
                    return Result<void>::Failure(MakeError(PhysicsErrors::MaterialDescriptorInvalid));
            }
            for (const auto vertex : mesh.vertices) {
                if (!FitsTilePoint(payload.pose, vertex, extent))
                    return Result<void>::Failure(MakeError(PhysicsErrors::DescriptorInvalid));
            }
            return Result<void>::Success();
        }

        /** @brief Bound work before scanning holes. A solid cell contributes two faces and one unambiguous Scene slot. */
        Result<void> ValidateTileGrid(const Detail::StaticTilePayload &payload, const LoadedPhysicsHeightField &grid, float extent) {
            if (grid.cellHoles.size() > Detail::MaximumStaticTileTriangles / 2)
                return Result<void>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
            const auto &colliders = payload.collision.colliders;
            if (colliders.size() != static_cast<std::size_t>(std::ranges::count(grid.cellHoles, 0)))
                return Result<void>::Failure(MakeError(PhysicsErrors::DescriptorInvalid));
            std::size_t ordinal{};
            for (std::size_t cell = 0; cell < grid.cellHoles.size(); ++cell) {
                if (grid.cellHoles[cell])
                    continue;
                const auto &collider = colliders[ordinal];
                if (!MatchesTileCollider(collider, grid.descriptor.subresource, grid.cellMaterials[cell]))
                    return Result<void>::Failure(MakeError(PhysicsErrors::MaterialDescriptorInvalid));
                const auto previous = std::span{colliders}.first(ordinal);
                if (!collider.collider ||
                    std::ranges::find(previous, collider.collider, &PhysicsSceneColliderBinding::collider) != previous.end())
                    return Result<void>::Failure(MakeError(PhysicsErrors::DescriptorInvalid));
                ++ordinal;
            }
            for (std::size_t i = 0; i < grid.samples.size(); ++i) {
                if (!FitsTilePoint(payload.pose, Detail::StaticTileSample(grid, i), extent))
                    return Result<void>::Failure(MakeError(PhysicsErrors::DescriptorInvalid));
            }
            return Result<void>::Success();
        }

        /** @brief Match the exact cache artifact, local bounds and placement before interpreting its tables. */
        Result<void> ValidateTilePayload(const Detail::StaticTilePayload &payload, const PhysicsStaticTileContent &content,
                                         const PhysicsWorldSettings &settings) {
            const auto *mesh = payload.lease.TriangleMesh();
            const auto *grid = payload.lease.HeightField();
            if (!mesh && !grid)
                return Result<void>::Failure(MakeError(PhysicsErrors::OperationUnsupported));
            const auto &actual = payload.lease.Descriptor();
            const auto &bounds = mesh ? mesh->bounds : grid->bounds;
            const auto &expected = content.shape;
            if (actual.asset != expected.asset || actual.subresource != expected.subresource || actual.kind != expected.kind ||
                actual.cacheKeyDigest != expected.cacheKeyDigest || actual.payloadDigest != expected.payloadDigest ||
                actual.target != expected.target || bounds.minimum != content.bounds.minimum || bounds.maximum != content.bounds.maximum)
                return Result<void>::Failure(MakeError(PhysicsErrors::ShapeArtifactInvalid));
            if (const auto valid = ValidatePhysicsPose(payload.pose); valid.HasError())
                return valid;
            if (const auto valid = Detail::ValidateWorldOrigin(payload.pose, settings); valid.HasError())
                return valid;
            const auto extent = settings.Values().bounds.localHalfExtentMeters;
            return mesh ? ValidateTileMesh(payload, *mesh, extent) : ValidateTileGrid(payload, *grid, extent);
        }
    }  // namespace

    /** @copydoc Detail::PhysicsStaticTileExecution::Stage */
    Result<std::unique_ptr<Detail::PhysicsStaticTileExecution>> Detail::PhysicsStaticTileExecution::Stage(
        PhysicsWorld &world, const PhysicsStaticTileAdmission &admission, PhysicsStaticTileReceipt receipt,
        std::optional<StaticTilePayload> payload, CancellationToken lifetime) {
        using Output = Result<std::unique_ptr<PhysicsStaticTileExecution>>;
        auto &owner = *world.impl_;
        if (owner.runtime->ownerThread != std::this_thread::get_id())
            return Output::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        if (owner.state == PhysicsWorldState::ActiveNull)
            return Output::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (!owner.HasIdleSolver() || HasPendingCanonicalSceneBodies(owner.native))
            return Output::Failure(MakeError(PhysicsErrors::InvalidState));
        if (receipt.producer.world != owner.identity)
            return Output::Failure(MakeError(PhysicsErrors::HandleWorldMismatch));
        if (const auto capacity = owner.CheckPublicationRevisionCapacity(); capacity.HasError())
            return Output::Failure(capacity.ErrorValue());
        const auto update = admission.ReadPending(receipt);
        if (update.HasError())
            return Output::Failure(update.ErrorValue());
        if (lifetime.IsCancellationRequested())
            return Output::Failure(MakeError(PhysicsErrors::QueryCancelled));
        if (payload.has_value() != update.Value().content.has_value())
            return Output::Failure(MakeError(PhysicsErrors::DescriptorInvalid));
        if (payload) {
            if (auto valid = ValidateTilePayload(*payload, *update.Value().content, owner.settings); valid.HasError())
                return Output::Failure(valid.ErrorValue());
        }
        try {
            StaticTilePlan plan{receipt, update.Value(), std::move(payload)};
            auto prepared = PrepareCanonicalStaticTile(owner.native, plan);
            if (prepared.HasError())
                return Output::Failure(prepared.ErrorValue());
            auto state = std::make_unique<PhysicsSceneBodyPreparation::Impl>(owner, std::move(prepared).Value());
            auto batch = std::make_unique<PhysicsSceneBodyPreparation>(PhysicsSceneBodyPreparation::ConstructionKey{}, std::move(state));
            return Output::Success(std::unique_ptr<PhysicsStaticTileExecution>(
                new PhysicsStaticTileExecution(receipt, std::move(lifetime), std::move(batch))));
        } catch (const std::bad_alloc &) {
            return Output::Failure(MakeError(PhysicsErrors::CapacityExceeded));
        }
    }

    /** @copydoc Detail::PhysicsStaticTileExecution::Publish */
    Result<PhysicsStaticTileReceipt> Detail::PhysicsStaticTileExecution::Publish(PhysicsStaticTileAdmission &admission) {
        using Output = Result<PhysicsStaticTileReceipt>;
        if (std::this_thread::get_id() != thread_)
            return Output::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        if (!batch_)
            return Output::Failure(MakeError(PhysicsErrors::InvalidState));
        if (const auto pending = admission.ReadPending(receipt_); pending.HasError()) {
            batch_.reset();
            return Output::Failure(pending.ErrorValue());
        }
        if (const auto valid = batch_->ValidatePublication(); valid.HasError()) {
            batch_.reset();
            return admission.Complete(receipt_, PhysicsStaticTileOutcome::Failed);
        }
        if (lifetime_.IsCancellationRequested()) {
            batch_.reset();
            return admission.Complete(receipt_, PhysicsStaticTileOutcome::Cancelled);
        }
        // There is no callback or producer interleaving between the two owner-lane publications.
        batch_->Publish();
        batch_.reset();
        return admission.Complete(receipt_, PhysicsStaticTileOutcome::Applied);
    }

    /** @copydoc PhysicsWorld::PrepareSceneBodies */
    Result<std::unique_ptr<PhysicsSceneBodyPreparation>> PhysicsWorld::PrepareSceneBodies(
        const std::span<const PhysicsSceneBodyDescriptor> descriptors) const {
        using Preparation = Result<std::unique_ptr<PhysicsSceneBodyPreparation>>;
        if (impl_->runtime->ownerThread != std::this_thread::get_id())
            return Preparation::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        if (impl_->state == PhysicsWorldState::ActiveNull)
            return Preparation::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (!impl_->HasIdleSolver())
            return Preparation::Failure(MakeError(PhysicsErrors::InvalidState));
        if (auto capacity = impl_->CheckPublicationRevisionCapacity(); capacity.HasError())
            return Preparation::Failure(capacity.ErrorValue());
        for (const auto &descriptor : descriptors)
            if (const auto origin = Detail::ValidateWorldOrigin(descriptor.body.pose, impl_->settings); origin.HasError())
                return Preparation::Failure(origin.ErrorValue());
        auto prepared = Detail::PrepareCanonicalSceneBodies(impl_->native, impl_->identity, descriptors);
        if (prepared.HasError())
            return Preparation::Failure(prepared.ErrorValue());
        auto state = std::make_unique<PhysicsSceneBodyPreparation::Impl>(*impl_, std::move(prepared).Value());
        return Preparation::Success(
            std::make_unique<PhysicsSceneBodyPreparation>(PhysicsSceneBodyPreparation::ConstructionKey{}, std::move(state)));
    }

    /** @copydoc PhysicsWorld::PrepareSceneGroup */
    Result<std::unique_ptr<PhysicsSceneBodyPreparation>> PhysicsWorld::PrepareSceneGroup(
        const std::span<const PhysicsSceneGroupShape> shapes, const std::span<const PhysicsSceneGroupBody> bodies) const {
        using Preparation = Result<std::unique_ptr<PhysicsSceneBodyPreparation>>;
        if (impl_->runtime->ownerThread != std::this_thread::get_id())
            return Preparation::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        if (impl_->state == PhysicsWorldState::ActiveNull)
            return Preparation::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (!impl_->HasIdleSolver())
            return Preparation::Failure(MakeError(PhysicsErrors::InvalidState));
        if (const auto capacity = impl_->CheckPublicationRevisionCapacity(); capacity.HasError())
            return Preparation::Failure(capacity.ErrorValue());
        for (const auto &body : bodies)
            if (const auto origin = Detail::ValidateWorldOrigin(body.descriptor.body.pose, impl_->settings); origin.HasError())
                return Preparation::Failure(origin.ErrorValue());
        try {
            auto recipes = Detail::PrepareGroupConstructionRecipes(impl_->runtime->stateRecipes, shapes);
            if (recipes.HasError())
                return Preparation::Failure(recipes.ErrorValue());
            auto prepared = Detail::PrepareCanonicalSceneBodies(impl_->native, impl_->identity, {}, shapes, bodies, recipes.Value());
            if (prepared.HasError())
                return Preparation::Failure(prepared.ErrorValue());
            auto state = std::make_unique<PhysicsSceneBodyPreparation::Impl>(*impl_, std::move(prepared).Value());
            return Preparation::Success(
                std::make_unique<PhysicsSceneBodyPreparation>(PhysicsSceneBodyPreparation::ConstructionKey{}, std::move(state)));
        } catch (const std::bad_alloc &) {
            return Preparation::Failure(MakeError(PhysicsErrors::CapacityExceeded));
        }
    }

    /** @copydoc PhysicsWorld::CreateSceneShape */
    Result<ShapeHandle> PhysicsWorld::CreateSceneShape(const PhysicsShapeDescriptor &descriptor) const {
        if (impl_->runtime->ownerThread != std::this_thread::get_id())
            return Result<ShapeHandle>::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        if (impl_->state == PhysicsWorldState::ActiveNull)
            return Result<ShapeHandle>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (!impl_->HasIdleSolver() || Detail::HasPendingCanonicalSceneBodies(impl_->native))
            return Result<ShapeHandle>::Failure(MakeError(PhysicsErrors::InvalidState));
        if (const Result<void> valid = ValidatePhysicsShapeDescriptor(descriptor); valid.HasError())
            return Result<ShapeHandle>::Failure(valid.ErrorValue());
        auto recipe = Detail::PrepareAnalyticConstructionRecipe(impl_->runtime->stateRecipes, descriptor);
        if (recipe.HasError())
            return Result<ShapeHandle>::Failure(recipe.ErrorValue());
        return Detail::CreateCanonicalSceneShape(impl_->native, impl_->identity, descriptor, &recipe.Value());
    }

    namespace {
        Result<void> ValidateCompoundInputs(PhysicsWorldId expectedWorld, std::span<const PhysicsSceneShapeInstance> instances) {
            if (instances.empty())
                return Result<void>::Failure(MakeError(PhysicsErrors::DescriptorInvalid, "A scene compound shape requires a child shape."));
            for (const PhysicsSceneShapeInstance &instance : instances) {
                if (const Result<void> owner = ValidatePhysicsHandleOwner(instance.shape, expectedWorld); owner.HasError())
                    return Result<void>::Failure(owner.ErrorValue());
                if (const Result<void> pose = ValidatePhysicsPose(instance.localPose); pose.HasError())
                    return Result<void>::Failure(pose.ErrorValue());
            }
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc PhysicsWorld::CreateSceneCompoundShape */
    Result<ShapeHandle> PhysicsWorld::CreateSceneCompoundShape(const std::span<const PhysicsSceneShapeInstance> instances) const {
        if (impl_->runtime->ownerThread != std::this_thread::get_id())
            return Result<ShapeHandle>::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        if (impl_->state == PhysicsWorldState::ActiveNull)
            return Result<ShapeHandle>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (!impl_->HasIdleSolver() || Detail::HasPendingCanonicalSceneBodies(impl_->native))
            return Result<ShapeHandle>::Failure(MakeError(PhysicsErrors::InvalidState));
        if (auto inputs = ValidateCompoundInputs(impl_->identity, instances); inputs.HasError())
            return Result<ShapeHandle>::Failure(inputs.ErrorValue());
        auto recipe = Detail::PrepareCompoundConstructionRecipe(impl_->runtime->stateRecipes, impl_->native, instances);
        if (recipe.HasError())
            return Result<ShapeHandle>::Failure(recipe.ErrorValue());
        return Detail::CreateCanonicalSceneCompoundShape(impl_->native, impl_->identity, instances, &recipe.Value());
    }

    /** @copydoc PhysicsWorld::CreateSceneBody */
    Result<BodyHandle> PhysicsWorld::CreateSceneBody(const PhysicsSceneBodyDescriptor &descriptor) const {
        if (impl_->runtime->ownerThread != std::this_thread::get_id())
            return Result<BodyHandle>::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        if (impl_->state == PhysicsWorldState::ActiveNull)
            return Result<BodyHandle>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (!impl_->HasIdleSolver())
            return Result<BodyHandle>::Failure(MakeError(PhysicsErrors::InvalidState));
        if (const Result<void> valid = ValidatePhysicsBodyDescriptor(descriptor.body, impl_->identity); valid.HasError()) {
            impl_->RecordAdmissionDiagnostic(valid.ErrorValue(), descriptor.sceneEntity);
            return Result<BodyHandle>::Failure(valid.ErrorValue());
        }
        if (const auto origin = Detail::ValidateWorldOrigin(descriptor.body.pose, impl_->settings); origin.HasError()) {
            impl_->RecordAdmissionDiagnostic(origin.ErrorValue(), descriptor.sceneEntity);
            return Result<BodyHandle>::Failure(origin.ErrorValue());
        }
        if (const auto capacity = impl_->CheckPublicationRevisionCapacity(); capacity.HasError())
            return Result<BodyHandle>::Failure(capacity.ErrorValue());
        try {
            auto created = Detail::CreateCanonicalSceneBody(impl_->native, impl_->identity, descriptor);
            if (created.HasValue()) {
                Detail::SetCanonicalSceneEntity(impl_->native, created.Value(), descriptor.sceneEntity);
                impl_->InvalidateQueryEventPublication();
            }
            return created;
        } catch (const std::bad_alloc &) {
            return Result<BodyHandle>::Failure(
                MakeError(PhysicsErrors::CapacityExceeded, "Unable to retain bounded scene collider evidence before body publication."));
        }
    }

    /** @copydoc PhysicsWorld::CreateSceneConstraint */
    Result<ConstraintHandle> PhysicsWorld::CreateSceneConstraint(const PhysicsConstraintDescriptor &descriptor) const {
        if (impl_->runtime->ownerThread != std::this_thread::get_id())
            return Result<ConstraintHandle>::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        if (impl_->state == PhysicsWorldState::ActiveNull)
            return Result<ConstraintHandle>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (!impl_->HasIdleSolver() || Detail::HasPendingCanonicalSceneBodies(impl_->native))
            return Result<ConstraintHandle>::Failure(MakeError(PhysicsErrors::InvalidState));
        if (const Result<void> valid = ValidatePhysicsConstraintDescriptor(descriptor, impl_->identity); valid.HasError())
            return Result<ConstraintHandle>::Failure(valid.ErrorValue());
        if (std::holds_alternative<PhysicsBodyAnchor>(descriptor.second) &&
            descriptor.collisionPolicy == PhysicsJointCollisionPolicy::AllowBetweenBodies)
            return Result<ConstraintHandle>::Failure(
                MakeError(PhysicsErrors::OperationUnsupported,
                          "CanonicalV1 scene collision layers are closed; joints cannot enable contacts between their body endpoints."));
        return Detail::CreateCanonicalSceneConstraint(impl_->native, impl_->identity, descriptor);
    }

    /** @copydoc PhysicsWorld::DestroySceneConstraint */
    Result<void> PhysicsWorld::DestroySceneConstraint(const ConstraintHandle constraint) const {
        if (impl_->runtime->ownerThread != std::this_thread::get_id())
            return Result<void>::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        if (impl_->state == PhysicsWorldState::ActiveNull)
            return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (!impl_->HasIdleSolver() || Detail::HasPendingCanonicalSceneBodies(impl_->native))
            return Result<void>::Failure(MakeError(PhysicsErrors::InvalidState));
        if (const Result<void> valid = ValidatePhysicsHandleOwner(constraint, impl_->identity); valid.HasError())
            return valid;
        return Detail::DestroyCanonicalSceneConstraint(impl_->native, constraint);
    }

    namespace {
        /** @brief Admit only the complete post-step publication, including after a same-tick rollback. */
        [[nodiscard]] Result<void> CheckJoinedReadback(const auto &owner, const PhysicsPublishedTick &expected) {
            if (owner.runtime->ownerThread != std::this_thread::get_id())
                return Result<void>::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
            if (owner.state == PhysicsWorldState::ActiveNull)
                return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
            if (!owner.HasIdleSolver() || Detail::HasPendingCanonicalSceneBodies(owner.native))
                return Result<void>::Failure(MakeError(PhysicsErrors::InvalidState));
            const auto current = owner.publication.Snapshot();
            if (current.completedTick == 0 || current.completedTick != expected.completedTick ||
                current.publicationRevision != expected.publicationRevision || current.transformTick != current.completedTick ||
                current.eventTick != current.completedTick)
                return Result<void>::Failure(MakeError(PhysicsErrors::QuerySnapshotStale));
            return Result<void>::Success();
        }

        /** @brief Require an exact owner and an idle native world before accepting any transient joint policy. */
        [[nodiscard]] Result<void> CheckJointPolicyChange(const auto &owner, ConstraintHandle constraint) {
            if (owner.runtime->ownerThread != std::this_thread::get_id())
                return Result<void>::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
            if (owner.state == PhysicsWorldState::ActiveNull)
                return Result<void>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
            if (!owner.HasIdleSolver() || Detail::HasPendingCanonicalSceneBodies(owner.native))
                return Result<void>::Failure(MakeError(PhysicsErrors::InvalidState));
            if (auto valid = ValidatePhysicsHandleOwner(constraint, owner.identity); valid.HasError())
                return valid;
            if (owner.runtime->stateBuild)
                return Result<void>::Failure(
                    MakeError(PhysicsErrors::ProfileUnsupported, "Snapshot profiles cannot restore runtime joint policies."));
            return Result<void>::Success();
        }

        /** @brief A drive may brake at zero speed. Effort must be positive and stay in the canonical dynamics range. */
        [[nodiscard]] bool ValidVelocityDrive(const PhysicsHingeVelocityDrive &drive) noexcept {
            return std::isfinite(drive.targetRadiansPerSecond) && std::abs(drive.targetRadiansPerSecond) <= MaximumPhysicsAngularSpeed &&
                   drive.maximumTorqueNewtonMeters > 0 && drive.maximumTorqueNewtonMeters <= MaximumPhysicsTorqueNewtonMeters;
        }

        /** @brief Slider targets use linear speed and force bounds, independent of angular policy. */
        [[nodiscard]] bool ValidVelocityDrive(const PhysicsSliderVelocityDrive &drive) noexcept {
            return std::isfinite(drive.targetMetersPerSecond) && std::abs(drive.targetMetersPerSecond) <= MaximumPhysicsLinearSpeed &&
                   drive.maximumForceNewtons > 0 && drive.maximumForceNewtons <= MaximumPhysicsForceNewtons;
        }
    }  // namespace

    /** @copydoc PhysicsWorld::ConfigureJointVelocityDrive */
    Result<void> PhysicsWorld::ConfigureJointVelocityDrive(ConstraintHandle constraint, std::optional<PhysicsJointVelocityDrive> drive) {
        if (auto ready = CheckJointPolicyChange(*impl_, constraint); ready.HasError())
            return ready;
        if (drive && !std::visit([](const auto &value) {
            return ValidVelocityDrive(value);
        }, *drive))
            return Result<void>::Failure(
                MakeError(PhysicsErrors::DescriptorInvalid, "Expected a bounded joint speed and a positive force or torque cap."));
        return Detail::ConfigureCanonicalJointVelocityDrive(impl_->native, constraint, drive);
    }

    /** @copydoc PhysicsWorld::ConfigureJointBreak */
    Result<void> PhysicsWorld::ConfigureJointBreak(ConstraintHandle constraint, std::optional<PhysicsJointBreakLimits> limits) {
        if (auto ready = CheckJointPolicyChange(*impl_, constraint); ready.HasError())
            return ready;
        if (limits) {
            const auto valid = [](std::optional<double> value) {
                return !value || (std::isfinite(*value) && *value > 0);
            };
            if ((!limits->forceNewtons && !limits->torqueNewtonMeters) || !valid(limits->forceNewtons) ||
                !valid(limits->torqueNewtonMeters))
                return Result<void>::Failure(MakeError(PhysicsErrors::DescriptorInvalid));
            try {
                impl_->jointBreaks.reserve(MaximumBreakableJoints);
            } catch (const std::bad_alloc &) {
                return Result<void>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
            }
        }
        return Detail::ConfigureCanonicalJointBreak(impl_->native, constraint, limits);
    }

    /** @copydoc PhysicsWorld::ReadJointBreakEvents */
    Result<std::size_t> PhysicsWorld::ReadJointBreakEvents(const PhysicsPublishedTick &expected,
                                                           std::span<PhysicsJointBreakEvent> output) const {
        using Output = Result<std::size_t>;
        if (auto ready = CheckJoinedReadback(*impl_, expected); ready.HasError())
            return Output::Failure(ready.ErrorValue());
        if (output.size() < impl_->jointBreaks.size())
            return Output::Failure(MakeError(PhysicsErrors::CapacityExceeded));
        std::ranges::copy(impl_->jointBreaks, output.begin());
        return Output::Success(impl_->jointBreaks.size());
    }

    /** @copydoc PhysicsWorld::ReadDynamicBodyStates */
    Result<void> PhysicsWorld::ReadDynamicBodyStates(const PhysicsPublishedTick &expected, const std::span<const BodyHandle> bodies,
                                                     const std::span<PhysicsBodyState> output) const {
        if (const auto ready = CheckJoinedReadback(*impl_, expected); ready.HasError())
            return ready;
        if (bodies.empty())
            return Result<void>::Failure(MakeError(PhysicsErrors::DescriptorInvalid, "A body read requires at least one handle."));
        if (bodies.size() > MaximumDynamicBodyReadback || bodies.size() > output.size())
            return Result<void>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
        std::array<PhysicsBodyState, MaximumDynamicBodyReadback> staged{};
        for (std::size_t index = 0; index < bodies.size(); ++index) {
            const auto previous = bodies.first(index);
            if (std::ranges::find(previous, bodies[index]) != previous.end())
                return Result<void>::Failure(MakeError(PhysicsErrors::DescriptorInvalid, "Duplicate body in a dynamic pose read."));
            const auto observed = Detail::ReadCanonicalSceneBodyReconciliation(impl_->native, impl_->identity, bodies[index]);
            if (observed.HasError())
                return Result<void>::Failure(observed.ErrorValue());
            if (observed.Value().observedMotion != PhysicsMotionType::Dynamic)
                return Result<void>::Failure(MakeError(PhysicsErrors::TransformAuthorityViolation));
            if (const auto valid = ValidatePhysicsBodyState(observed.Value().state, impl_->identity); valid.HasError())
                return valid;
            staged[index] = observed.Value().state;
        }
        std::ranges::copy(std::span{staged}.first(bodies.size()), output.begin());
        return Result<void>::Success();
    }

    /** @copydoc PhysicsWorld::ReadSceneActivation */
    Result<PhysicsActivationObservation> PhysicsWorld::ReadSceneActivation() const {
        if (impl_->runtime->ownerThread != std::this_thread::get_id())
            return Result<PhysicsActivationObservation>::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        if (impl_->state == PhysicsWorldState::ActiveNull)
            return Result<PhysicsActivationObservation>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (!impl_->HasIdleSolver())
            return Result<PhysicsActivationObservation>::Failure(MakeError(PhysicsErrors::InvalidState));
        return Detail::ReadCanonicalSceneActivation(impl_->native, impl_->identity);
    }

    /** @copydoc PhysicsWorld::ReadContinuousCollision */
    Result<PhysicsContinuousCollisionObservation> PhysicsWorld::ReadContinuousCollision() const {
        if (impl_->runtime->ownerThread != std::this_thread::get_id())
            return Result<PhysicsContinuousCollisionObservation>::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        if (impl_->state == PhysicsWorldState::ActiveNull)
            return Result<PhysicsContinuousCollisionObservation>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (!impl_->HasIdleSolver())
            return Result<PhysicsContinuousCollisionObservation>::Failure(MakeError(PhysicsErrors::InvalidState));
        auto observed = Detail::ReadCanonicalContinuousCollision(impl_->native);
        if (observed.HasError())
            return observed;
        auto value = std::move(observed).Value();
        value.world = impl_->identity;
        return Result<PhysicsContinuousCollisionObservation>::Success(std::move(value));
    }

    /** @copydoc PhysicsWorld::ReadSceneJointState */
    Result<PhysicsJointState> PhysicsWorld::ReadSceneJointState(const ConstraintHandle constraint) const {
        if (impl_->runtime->ownerThread != std::this_thread::get_id())
            return Result<PhysicsJointState>::Failure(MakeError(PhysicsErrors::ThreadAffinityViolation));
        if (impl_->state == PhysicsWorldState::ActiveNull)
            return Result<PhysicsJointState>::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (!impl_->HasIdleSolver())
            return Result<PhysicsJointState>::Failure(MakeError(PhysicsErrors::InvalidState));
        if (const Result<void> valid = ValidatePhysicsHandleOwner(constraint, impl_->identity); valid.HasError())
            return Result<PhysicsJointState>::Failure(valid.ErrorValue());
        return Detail::ReadCanonicalSceneJointState(impl_->native, constraint);
    }
}  // namespace Horo::Physics
