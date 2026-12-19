#include "../internal/PhysicsSceneHostAccess.h"
#include "PhysicsSceneStateStorage.h"

#include <new>
#include <stdexcept>
#include <utility>

namespace Horo::Physics::Detail {
    /** @copydoc PreparedPhysicsSceneCapture::Initialize */
    Result<void> PreparedPhysicsSceneCapture::Initialize(const PhysicsStructuralState &state,
                                                         const Runtime::PersistentEntityIdentityMap &identities,
                                                         const SceneStateStoragePolicy &policy, const Sha256Digest &content,
                                                         std::shared_ptr<const void> contentLease) {
        if (!HasSceneStateContent(content, contentLease))
            return Result<void>::Failure(MakeError(PhysicsErrors::ProfileUnsupported));
        auto projection = PhysicsSceneStateProjection::Build(*state.world, state, identities, policy.projection);
        if (projection.HasError())
            return Result<void>::Failure(projection.ErrorValue());
        projection_ = std::make_unique<PhysicsSceneStateProjection>(std::move(projection).Value());
        auto remaining =
            SceneStateRemainingBytes(policy.maximumRetainedBytes, std::array{sizeof(*this), projection_->RetainedPayloadBytes()});
        if (remaining.HasError())
            return Result<void>::Failure(remaining.ErrorValue());
        const auto &bindings = projection_->Bindings();
        const PhysicsStateCaptureConfiguration configuration{.snapshotSlots = policy.snapshotSlots,
                                                             .maximumRetainedBytes = remaining.Value(),
                                                             .content = projection_->ContentFingerprint(content),
                                                             .bodies = bindings.bodies,
                                                             .shapes = bindings.shapes,
                                                             .constraints = bindings.constraints,
                                                             .contentLease = std::move(contentLease),
                                                             .owners = projection_->OwnerRecords()};
        auto configured = state.world->ConfigureStateSnapshots(configuration);
        if (configured.HasError())
            return Result<void>::Failure(configured.ErrorValue());
        configurationBytes_ = configured.Value();
        auto owner = PhysicsWorldStateRestartAccess::ConfigurationOwner(*state.world);
        if (owner.HasError())
            return Result<void>::Failure(owner.ErrorValue());
        configuration_ = std::move(owner).Value();
        return Result<void>::Success();
    }

    /** @copydoc PhysicsSceneStateTarget::PrepareCapture */
    Result<std::shared_ptr<PreparedPhysicsSceneCapture>> PhysicsSceneStateTarget::PrepareCapture(
        const Runtime::PersistentEntityIdentityMap &identities, const SceneStateStoragePolicy &policy, const Sha256Digest &content,
        std::shared_ptr<const void> contentLease) const {
        using Outcome = Result<std::shared_ptr<PreparedPhysicsSceneCapture>>;
        auto state = CoveredOwner(true);
        if (state.HasError())
            return Outcome::Failure(state.ErrorValue());
        return ConfigureCapture(*state.Value(), identities, policy, content, std::move(contentLease));
    }

    /** @copydoc PhysicsSceneStateTarget::JoinedOwner */
    Result<std::shared_ptr<PhysicsStructuralState>> PhysicsSceneStateTarget::JoinedOwner(bool published) const {
        using Outcome = Result<std::shared_ptr<PhysicsStructuralState>>;
        auto state = Validate();
        if (state.HasError())
            return state;
        if (published_ != published || candidate_->characterBindings_.empty() ||
            candidate_->characterBindings_.size() != candidate_->character_->ActiveControllerCount() ||
            state.Value()->world->State() != PhysicsWorldState::ActiveSolver)
            return Outcome::Failure(MakeError(PhysicsErrors::OperationUnsupported));
        if (auto peer = ValidateCharacterPeer(); peer.HasError())
            return Outcome::Failure(peer.ErrorValue());
        if (candidate_->characterBindings_.size() > Character::CharacterStateLimits{}.controllers)
            return Outcome::Failure(MakeError(PhysicsErrors::CapacityExceeded));
        return state;
    }

    /** @copydoc PhysicsSceneStateTarget::PrepareJoinedCapture */
    Result<std::shared_ptr<PreparedPhysicsSceneCapture>> PhysicsSceneStateTarget::PrepareJoinedCapture(
        const Runtime::PersistentEntityIdentityMap &identities, const SceneStateStoragePolicy &policy, const Sha256Digest &content,
        std::shared_ptr<const void> contentLease) const {
        const auto state = JoinedOwner(true);
        if (state.HasError())
            return Result<std::shared_ptr<PreparedPhysicsSceneCapture>>::Failure(state.ErrorValue());
        return ConfigureCapture(*state.Value(), identities, policy, content, std::move(contentLease));
    }

    /** @copydoc PhysicsSceneStateTarget::ConfigureCapture */
    Result<std::shared_ptr<PreparedPhysicsSceneCapture>> PhysicsSceneStateTarget::ConfigureCapture(
        const PhysicsStructuralState &state, const Runtime::PersistentEntityIdentityMap &identities, const SceneStateStoragePolicy &policy,
        const Sha256Digest &content, std::shared_ptr<const void> contentLease) const {
        using Outcome = Result<std::shared_ptr<PreparedPhysicsSceneCapture>>;
        try {
            auto result = std::shared_ptr<PreparedPhysicsSceneCapture>{new PreparedPhysicsSceneCapture{*this}};
            if (auto prepared = result->Initialize(state, identities, policy, content, std::move(contentLease)); prepared.HasError())
                return Outcome::Failure(prepared.ErrorValue());
            return Outcome::Success(std::move(result));
        } catch (const std::bad_alloc &) {
            return Outcome::Failure(MakeError(PhysicsErrors::CapacityExceeded));
        } catch (const std::length_error &) {
            return Outcome::Failure(MakeError(PhysicsErrors::CapacityExceeded));
        }
    }

    /** @copydoc PreparedPhysicsSceneCapture::Capture */
    Result<PhysicsStateSnapshotLease> PreparedPhysicsSceneCapture::Capture() const {
        auto state = target_.CoveredOwner(true);
        if (state.HasError())
            return Result<PhysicsStateSnapshotLease>::Failure(state.ErrorValue());
        return PhysicsWorldStateRestartAccess::CaptureConfigured(*state.Value()->world, configuration_);
    }

    namespace {
        /** @brief The Scene advances Character against the previous publication, then advances Physics.
         * Refresh the query view only after both owners have committed the same tick.
         */
        Result<void> JoinPublication(const PhysicsSceneHostScope &scope, const Runtime::RuntimeSaveCaptureProvenance &provenance) {
            const auto physics = scope.physics.PublishedTick();
            if (scope.scene.value != provenance.sceneIncarnation || !physics.completedTick ||
                scope.character.PublishedTick().completedTick != physics.completedTick)
                return Result<void>::Failure(MakeError(Character::CharacterErrors::QuerySnapshotStale));
            return scope.character.RefreshPhysicsSnapshot(scope.physics.Identity(), physics.publicationRevision);
        }

        Result<Character::CharacterStateSource> ProjectController(const PhysicsSceneHostScope &scope,
                                                                  const PhysicsSceneCharacterBinding &row,
                                                                  const CharacterSaveProfile &profile,
                                                                  const PhysicsSceneStateProjection &projection) {
            using Outcome = Result<Character::CharacterStateSource>;
            Character::CharacterStateSource source{{row.object.value, row.component.value, profile.sceneRevision, profile.profileRevision},
                                                   row.handle,
                                                   {},
                                                   {}};
            const auto pose = scope.character.ControllerLocomotionSnapshot(row.handle);
            if (pose.HasError()) {
                // Initial placement and teleport have a transform without a committed movement result.
                if (pose.ErrorValue().code.Value() == Character::CharacterErrors::InvalidState.code.Value() &&
                    scope.character.ControllerTransform(row.handle).HasValue())
                    return Outcome::Success(source);
                return Outcome::Failure(pose.ErrorValue());
            }
            const auto &movement = pose.Value().movement;
            if (movement.grounded) {
                source.shape = PhysicsStateShapeBinding{projection.ShapeId(movement.groundShape), movement.groundShape};
                if (movement.groundBody)
                    source.body = PhysicsStateBodyBinding{projection.BodyId(*movement.groundBody), *movement.groundBody};
            }
            return Outcome::Success(source);
        }
    }  // namespace

    /** @copydoc PreparedPhysicsSceneCapture::CaptureJoined */
    Result<CharacterSaveCut> PreparedPhysicsSceneCapture::CaptureJoined(const Runtime::RuntimeSaveCaptureProvenance &provenance,
                                                                        const CharacterSaveProfile &profile) const {
        using Outcome = Result<CharacterSaveCut>;
        const auto state = target_.JoinedOwner(true);
        if (state.HasError())
            return Outcome::Failure(state.ErrorValue());
        if (auto exact = PhysicsWorldStateRestartAccess::ValidateConfigured(*state.Value()->world, configuration_, 0); exact.HasError())
            return Outcome::Failure(exact.ErrorValue());
        auto borrowed = PhysicsSceneHostAccess::Borrow(*target_.candidate_);
        if (borrowed.HasError())
            return Outcome::Failure(borrowed.ErrorValue());
        const auto &scope = borrowed.Value();
        if (auto joined = JoinPublication(scope, provenance); joined.HasError())
            return Outcome::Failure(joined.ErrorValue());
        try {
            std::vector<Character::CharacterStateSource> sources;
            sources.reserve(scope.characterBindings.size());
            for (const auto &row : scope.characterBindings) {
                auto source = ProjectController(scope, row, profile, *projection_);
                if (source.HasError())
                    return Outcome::Failure(source.ErrorValue());
                sources.push_back(std::move(source).Value());
            }
            std::ranges::sort(sources, {}, [](const auto &source) {
                return std::pair{source.binding.object, source.binding.component};
            });
            return CharacterStateSaveAdapter::CaptureJoined(scope.character, scope.physics, provenance, profile, sources);
        } catch (const std::bad_alloc &) {
            return Outcome::Failure(MakeError(PhysicsErrors::CapacityExceeded));
        }
    }

    /** @copydoc PreparedPhysicsSceneCapture::RetainedPayloadBytes */
    std::size_t PreparedPhysicsSceneCapture::RetainedPayloadBytes() const noexcept {
        return SceneStatePayloadSum(std::array{sizeof(*this), projection_ ? projection_->RetainedPayloadBytes() : 0, configurationBytes_});
    }
}  // namespace Horo::Physics::Detail
