#include "CharacterWorldInternal.h"
#include "Horo/Physics/PhysicsWorld.h"

#include <cmath>
#include <tuple>

namespace Horo::Character::Detail {
    namespace {
        /** @brief Require an explicit finite mass window and transfers that never amplify inbound speed. */
        bool ValidProfile(const CharacterPushProfile &policy) noexcept {
            const auto positive = [](float value) {
                return std::isfinite(value) && value > 0;
            };
            const auto transfer = [](float value) {
                return value >= 0 && value <= 1;
            };
            const auto limit = [&](float value) {
                return positive(value) && value <= Physics::MaximumPhysicsImpulseNewtonSeconds;
            };
            return positive(policy.virtualMass) && positive(policy.minimumMass) && positive(policy.maximumMass) &&
                   policy.minimumMass <= policy.maximumMass && transfer(policy.normalTransfer) && transfer(policy.tangentTransfer) &&
                   limit(policy.perContact) && limit(policy.perBody) && limit(policy.perTick) && policy.maximumBodies > 0 &&
                   policy.maximumBodies <= MaximumPushContacts && policy.wake <= Physics::PhysicsWakePolicy::WakeIfSleeping;
        }

        /** @brief No pointer value, query callback ordinal or worker identity participates in reduction. */
        auto ContactKey(const CharacterPushContact &contact) noexcept {
            const auto &hit = *contact.hit;
            return std::tie(contact.controller, hit.body, hit.subshape, hit.point, hit.normal, hit.shape);
        }
    }  // namespace

    /** @copydoc CharacterSceneFixedAccess::CommitOneWayPush */
    Result<void> CharacterSceneFixedAccess::CommitOneWayPush(CharacterWorld &world, const CharacterSceneTickAttempt attempt,
                                                             Physics::PhysicsWorld &physics, const CharacterPushProfile &profile,
                                                             const CancellationToken &lifetime) {
        const auto &impl = *world.impl_;
        if (const auto owner = RequireOwnerThread(impl.ownerThread); owner.HasError())
            return owner;
        const auto &stage = impl.stagedSceneTick;
        if (!stage || stage->attempt != attempt || stage->hasPlatformTargets || impl.state.load() != CharacterWorldState::Active)
            return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
        if (!ValidProfile(profile))
            return Result<void>::Failure(MakeError(CharacterErrors::DescriptorInvalid));

        std::array<CharacterPushContact, MaximumPushContacts> storage{};
        const auto capacity = std::min<std::size_t>(storage.size(), impl.settings.Values().capacities.maximumStagedImpulses);
        std::size_t count{};
        for (const auto &movement : impl.fastPath.MovementResults()) {
            if (movement.truncated)
                return Result<void>::Failure(MakeError(CharacterErrors::CapacityExceeded, "Incomplete push evidence."));
            for (const auto &hit : std::span{movement.contacts}.first(movement.contactCount)) {
                if (!hit.body || !hit.impactVelocityMetersPerSecond)
                    continue;
                if (count == capacity)
                    return Result<void>::Failure(MakeError(CharacterErrors::CapacityExceeded));
                storage[count++] = {movement.controller, &hit};
            }
        }
        auto contacts = std::span{storage}.first(count);
        std::ranges::sort(contacts, std::less<>{}, ContactKey);
        const auto &owner = impl.descriptor;
        const CharacterPushFrame frame{profile,
                                       owner.physicsWorld,
                                       owner.physicsSnapshotRevision,
                                       owner.collisionFilterGeneration,
                                       attempt.tick,
                                       contacts};
        const auto previous = physics.PublishedTick();
        if (previous.completedTick == 0 || previous.completedTick == std::numeric_limits<std::uint64_t>::max() ||
            attempt.tick != previous.completedTick + 1 || previous.queryTick != previous.completedTick ||
            previous.publicationRevision != frame.revision)
            return Result<void>::Failure(MakeError(Physics::PhysicsErrors::QuerySnapshotStale));
        if (lifetime.IsCancellationRequested())
            return Result<void>::Failure(MakeError(Physics::PhysicsErrors::QueryCancelled));

        const Physics::PhysicsFixedTickInput input{.simulationTick = previous.completedTick + 1,
                                                   .sceneGeneration = owner.sceneGeneration,
                                                   .fixedDelta = stage->delta};
        if (const auto advanced = physics.AdvanceInternal(input, &frame); advanced.HasError())
            return advanced;
        Commit(world, attempt);
        return Result<void>::Success();
    }
}  // namespace Horo::Character::Detail
