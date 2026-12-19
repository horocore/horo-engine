#include "../internal/CharacterRestoreInput.h"
#include "Horo/Physics/CharacterPolicies.h"
#include "PhysicsSceneStateTarget.h"

#include <algorithm>
#include <cmath>

namespace Horo::Physics::Detail {
    namespace {
        using namespace Character;
        using RestoreTarget = Character::Detail::CharacterRestoreTarget;
        using Support = Character::Detail::RestoredSupport;
        using Controllers = std::vector<PhysicsSceneCharacterBinding>;

        /** @brief Match a new support by the solver mapping and the actual contact, including the authored compound child. */
        bool MatchesGround(const PhysicsWorld &physics, const CharacterGroundState &ground, const CharacterSweepHit &hit) {
            if (hit.trigger || hit.response != PhysicsQueryResponse::Block || hit.body.has_value() != (ground.binding.body != 0) ||
                (hit.subshape ? hit.subshape->Value() : 0) != ground.binding.child)
                return false;
            if (std::abs(hit.distanceMeters - ground.distance) > 0.001F || Math::Dot(hit.normal, ground.normal) < 0.999F)
                return false;
            std::optional<PhysicsStateBodyBinding> body;
            if (hit.body)
                body = PhysicsStateBodyBinding{ground.binding.body, *hit.body};
            return PhysicsWorldStateRestartAccess::MatchesSupport(physics, {ground.binding.shape, hit.shape}, body);
        }

        /** @brief Sweep the restored capsule against the reconstructed solver. Never replay a physical material handle. */
        Result<Support> ProbeSupport(PhysicsWorld &physics, const CharacterPhysicsQueryContext &query,
                                     const CharacterControllerDescriptor &descriptor, const CharacterControllerStateV1 &row,
                                     CharacterControllerHandle handle) {
            using Outcome = Result<Support>;
            auto capsule = descriptor.capsule;
            if (row.stance == CharacterStance::Crouched) {
                if (!descriptor.crouchedCapsule)
                    return Outcome::Failure(MakeError(CharacterErrors::DescriptorInvalid));
                capsule = *descriptor.crouchedCapsule;
            } else if (row.stance == CharacterStance::Custom) {
                capsule = {row.customRadius, row.customHalfHeight};
            }
            const auto distance = CharacterGroundProbeDistance(descriptor.maximumStepHeightMeters, descriptor.skinWidthMeters);
            const auto sweep = query.sweep(query.context, {handle,
                                                           descriptor.sceneGeneration,
                                                           descriptor.characterWorld,
                                                           descriptor.physicsWorld,
                                                           capsule,
                                                           row.position,
                                                           row.up,
                                                           row.up * -1.0F,
                                                           distance,
                                                           descriptor.collisionProfile,
                                                           descriptor.queryChannel,
                                                           0,
                                                           descriptor.selectors,
                                                           {}});
            if (sweep.HasError())
                return Outcome::Failure(sweep.ErrorValue());
            const auto &result = sweep.Value();
            if (result.truncated || result.hitCount > result.hits.size())
                return Outcome::Failure(MakeError(CharacterErrors::CapacityExceeded));
            for (const auto &hit : std::span{result.hits}.first(result.hitCount)) {
                if (!MatchesGround(physics, *row.ground, hit))
                    continue;
                return Outcome::Success({{row.ground->binding, hit.shape, hit.body},
                                         hit.material.value_or(descriptor.defaultMaterial),
                                         hit.material ? CharacterMaterialSource::Query : CharacterMaterialSource::DescriptorFallback,
                                         hit.surface,
                                         hit.surface ? CharacterSemanticSurfaceSource::Query : CharacterSemanticSurfaceSource::None,
                                         hit.point});
            }
            return Outcome::Failure(MakeError(CharacterErrors::HandleStale));
        }

        struct ControllerRebind final {
            PhysicsWorld &physics;
            const CharacterWorld &authored;
            CharacterWorld &fresh;
            const PhysicsSceneStateProjection &projection;
            const CanonicalRestartBindings &bindings;
            CharacterPhysicsQueryContext query;

            Result<RestoreTarget> Create(PhysicsSceneCharacterBinding &binding, const CharacterControllerStateV1 &row) const {
                using Outcome = Result<RestoreTarget>;
                auto source = authored.ControllerDescriptor(binding.handle);
                if (source.HasError())
                    return Outcome::Failure(source.ErrorValue());
                auto descriptor = std::move(source).Value();
                descriptor.characterWorld = fresh.Descriptor().identity;
                auto &excluded = descriptor.selectors.excludedBody;
                if (excluded) {
                    const auto id = projection.BodyId(*excluded);
                    const auto found = std::ranges::lower_bound(bindings.bodies, id, {}, &PhysicsStateBodyBinding::id);
                    if (!id || found == bindings.bodies.end() || found->id != id)
                        return Outcome::Failure(MakeError(CharacterErrors::HandleStale));
                    excluded = found->body;
                }
                auto controller = fresh.CreateController(descriptor);
                if (controller.HasError())
                    return Outcome::Failure(controller.ErrorValue());
                binding.handle = controller.Value();
                RestoreTarget target{binding.handle, {}};
                if (row.ground) {
                    auto support = ProbeSupport(physics, query, descriptor, row, binding.handle);
                    if (support.HasError())
                        return Outcome::Failure(support.ErrorValue());
                    target.support = std::move(support).Value();
                }
                return Outcome::Success(std::move(target));
            }
        };

        std::vector<CharacterStateBinding> AuthoredRoster(Controllers &bindings, const CharacterCheckpointHeaderV1 &expected) {
            std::ranges::sort(bindings, {}, [](const auto &binding) {
                return std::pair{binding.object.value, binding.component.value};
            });
            std::vector<CharacterStateBinding> roster;
            roster.reserve(bindings.size());
            for (const auto &binding : bindings)
                roster.push_back({binding.object.value, binding.component.value, expected.sceneRevision, expected.profileRevision});
            return roster;
        }

        Result<std::unique_ptr<CharacterWorld>> Rebuild(const ControllerRebind &rebind, std::unique_ptr<CharacterWorld> fresh,
                                                        Controllers &bindings, const CharacterSceneContinuation &input) {
            using Outcome = Result<std::unique_ptr<CharacterWorld>>;
            const auto roster = AuthoredRoster(bindings, input.expected);
            const auto decoded = CharacterStateCodecV1::Decode(input.bytes, input.expected, roster);
            if (decoded.HasError())
                return Outcome::Failure(decoded.ErrorValue());
            std::vector<RestoreTarget> targets;
            targets.reserve(bindings.size());
            for (std::size_t i = 0; i < bindings.size(); ++i) {
                auto target = rebind.Create(bindings[i], decoded.Value().controllers[i]);
                if (target.HasError())
                    return Outcome::Failure(target.ErrorValue());
                targets.push_back(std::move(target).Value());
            }
            return CharacterStateSaveAdapter::PrepareRestore(std::move(fresh), rebind.physics,
                                                             {input.bytes, input.expected, roster, targets});
        }
    }  // namespace

    /** @copydoc PhysicsSceneStateTarget::InstallControllers */
    Result<void> PhysicsSceneStateTarget::InstallControllers(const PhysicsStructuralState &state,
                                                             const PhysicsSceneStateProjection &projection,
                                                             const CanonicalRestartBindings &bindings,
                                                             const CharacterSceneContinuation &input) const {
        auto &previous = *candidate_->character_;
        auto &physics = *state.world;
        const auto publication = physics.PublishedTick();
        auto fresh = CharacterWorld::Prepare({scene_.value, physics.Identity(), state.evidence.collisionFilterGeneration,
                                              state.evidence.originGeneration, publication.publicationRevision},
                                             previous.Settings(), state.simulation.surfaces);
        if (fresh.HasError())
            return Result<void>::Failure(fresh.ErrorValue());
        const auto &owner = fresh.Value()->Descriptor();
        CharacterPhysicsQueryAdapter adapter(physics);
        auto query = adapter.Context({scene_.value, owner.identity, physics.Identity(), owner.collisionFilterGeneration,
                                      owner.originGeneration, publication.completedTick, publication.publicationRevision});
        Controllers controllers = candidate_->characterBindings_;
        ControllerRebind rebind{physics, previous, *fresh.Value(), projection, bindings, query};
        auto restored = Rebuild(rebind, std::move(fresh).Value(), controllers, input);
        if (restored.HasError())
            return Result<void>::Failure(restored.ErrorValue());
        if (auto activated = restored.Value()->Activate(); activated.HasError())
            return activated;
        std::vector<Runtime::SceneInitialPlacement> placements;
        placements.reserve(controllers.size());
        for (const auto &binding : controllers) {
            auto pose = restored.Value()->ControllerTransform(binding.handle);
            if (pose.HasError())
                return Result<void>::Failure(pose.ErrorValue());
            placements.emplace_back(binding.owner, pose.Value().position, pose.Value().heading);
        }
        candidate_->placements_.swap(placements);
        candidate_->characterBindings_.swap(controllers);
        candidate_->character_ = std::move(restored).Value();
        return CheckJoinedPublication();
    }

    /** @copydoc PhysicsSceneStateTarget::CheckJoinedPublication */
    Result<void> PhysicsSceneStateTarget::CheckJoinedPublication() const {
        if (auto peer = ValidateCharacterPeer(); peer.HasError())
            return peer;
        if (candidate_->character_->Descriptor().physicsSnapshotRevision != candidate_->physics_->PublishedTick().publicationRevision)
            return Result<void>::Failure(MakeError(PhysicsErrors::QuerySnapshotStale));
        return Result<void>::Success();
    }
}  // namespace Horo::Physics::Detail
