#include "../../internal/CharacterBodyPush.h"
#include "../../state/canonical/binding/CanonicalPhysicsStateBodyControl.h"
#include "../../world/settings/PhysicsWorldBindingValidation.h"
#include "../runtime/CanonicalPhysicsRuntimeInternal.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Horo::Physics::Detail {
    namespace {
        using Character::CharacterSurfaceContact;
        using Character::Detail::CharacterPushProfile;
        using Character::Detail::MaximumPushContacts;

        struct PointImpulse final {
            CanonicalSceneBodyRecord *record{};
            Math::Vec3 point;
            Math::Vec3 impulse;
        };

        struct BodyBudget final {
            BodyHandle body;
            double spent{};
        };

        /** @brief Round inward so conversion to solver precision cannot spend
         * more than the reserved impulse. */
        float BoundedComponent(double value) noexcept {
            const auto rounded = static_cast<float>(value);
            return std::abs(rounded) > std::abs(value) ? std::nextafter(rounded, 0.0F) : rounded;
        }

        /** @brief Accumulates absolute magnitudes, so opposing contacts cannot buy additional budget. */
        struct PushBatch final {
            std::array<PointImpulse, MaximumPushContacts> commands{};
            std::array<BodyBudget, MaximumPushContacts> bodies{};
            std::uint32_t count{};
            std::uint32_t distinct{};
            double total{};

            Result<void> Append(CanonicalSceneBodyRecord &record, Math::Vec3 point, std::array<double, 3> proposed,
                                const CharacterPushProfile &policy, std::uint32_t limit) {
                const auto magnitude = std::hypot(proposed[0], proposed[1], proposed[2]);
                if (!std::isfinite(magnitude))
                    return Result<void>::Failure(MakeError(PhysicsErrors::BodyStateNonFinite));
                if (magnitude == 0)
                    return Result<void>::Success();
                auto used = std::span{bodies}.first(distinct);
                auto found = std::ranges::find(used, record.handle, &BodyBudget::body);
                const auto spent = found == used.end() ? 0.0 : found->spent;
                const double amount =
                    std::min({magnitude, static_cast<double>(policy.perContact), policy.perBody - spent, policy.perTick - total});
                if (amount <= 0)
                    return Result<void>::Success();
                const auto scale = amount / magnitude;
                const Math::Vec3 impulse{BoundedComponent(proposed[0] * scale), BoundedComponent(proposed[1] * scale),
                                         BoundedComponent(proposed[2] * scale)};
                if (impulse == Math::Vec3{})
                    return Result<void>::Success();
                if (count >= limit || (found == used.end() && distinct >= policy.maximumBodies))
                    return Result<void>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
                if (found == used.end())
                    bodies[distinct++] = {record.handle, amount};
                else
                    found->spent += amount;
                total += amount;
                commands[count++] = {&record, point, impulse};
                return Result<void>::Success();
            }
        };

        /** @brief Relative contact velocity and reduced mass are sampled from the unchanged pre-step world. */
        Result<void> CollectPush(CanonicalWorld &world, const CharacterSurfaceContact &hit, const CharacterPushProfile &policy,
                                 std::uint32_t limit, float halfExtent, PushBatch &batch) {
            auto &records = world.scene.bodies;
            auto record = std::ranges::find(records, *hit.body, &CanonicalSceneBodyRecord::handle);
            if (record == records.end()) {
                // A query-only fixture can block motion, but never owns dynamic solver authority.
                if (std::ranges::any_of(world.query.fixtures, [&](const auto &entry) {
                    return entry.fixture.body == *hit.body && entry.fixture.shape == hit.shape;
                }))
                    return Result<void>::Success();
                return Result<void>::Failure(MakeError(PhysicsErrors::HandleStale));
            }
            if (record->policy.shape != hit.shape || !record->collision ||
                std::ranges::find(record->collision->colliders, hit.subshape, &PhysicsSceneColliderBinding::subshape) ==
                    record->collision->colliders.end())
                return Result<void>::Failure(MakeError(PhysicsErrors::HandleStale));
            JPH::BodyLockRead lock(world.native.system->GetBodyLockInterfaceNoLock(), record->nativeBody);
            if (!lock.Succeeded())
                return Result<void>::Failure(MakeError(PhysicsErrors::HandleStale));
            const auto &body = lock.GetBody();
            if (body.IsSensor() || !body.IsDynamic() || (!body.IsActive() && policy.wake == PhysicsWakePolicy::PreserveSleeping))
                return Result<void>::Success();
            if (!FitsWorldOrigin(hit.point, halfExtent))
                return Result<void>::Failure(MakeError(PhysicsErrors::DescriptorInvalid));
            const double inverseMass = body.GetMotionProperties()->GetInverseMass();
            if (!std::isfinite(inverseMass) || inverseMass < 0)
                return Result<void>::Failure(MakeError(PhysicsErrors::BodyStateNonFinite));
            if (inverseMass == 0)
                return Result<void>::Success();
            // Compare in the same precision as PhysicsBodyReconciliation, including exact endpoint masses.
            const float observedMass = 1.0F / static_cast<float>(inverseMass);
            if (observedMass < policy.minimumMass || observedMass > policy.maximumMass)
                return Result<void>::Success();

            const auto velocity = body.GetPointVelocity(ToNativePoint(hit.point));
            const auto inbound = *hit.impactVelocityMetersPerSecond;
            const std::array<double, 3> relative{double(inbound.x) - velocity.GetX(), double(inbound.y) - velocity.GetY(),
                                                 double(inbound.z) - velocity.GetZ()};
            const std::array<double, 3> normal{hit.normal.x, hit.normal.y, hit.normal.z};
            const double closing = relative[0] * normal[0] + relative[1] * normal[1] + relative[2] * normal[2];
            if (!std::isfinite(closing))
                return Result<void>::Failure(MakeError(PhysicsErrors::BodyStateNonFinite));
            if (closing >= 0)
                return Result<void>::Success();
            const auto mass = 1.0 / (inverseMass + 1.0 / policy.virtualMass);
            std::array<double, 3> proposed{};
            for (std::size_t axis = 0; axis < proposed.size(); ++axis) {
                const double component = closing * normal[axis];
                proposed[axis] = mass * (policy.normalTransfer * component + policy.tangentTransfer * (relative[axis] - component));
            }
            return batch.Append(*record, hit.point, proposed, policy, limit);
        }
    }  // namespace

    /** @copydoc ApplyCanonicalPush */
    Result<std::uint32_t> ApplyCanonicalPush(const CanonicalWorldHandle world, const Character::Detail::CharacterPushFrame &frame,
                                             std::uint32_t commandLimit, float halfExtent) {
        using Output = Result<std::uint32_t>;
        if (!world.value)
            return Output::Failure(MakeError(PhysicsErrors::CapabilityUnavailable));
        if (frame.contacts.size() > MaximumPushContacts)
            return Output::Failure(MakeError(PhysicsErrors::CapacityExceeded));
        auto &canonical = *static_cast<CanonicalWorld *>(world.value);
        const auto before = ReadCanonicalBodyControl();
        if (const auto admitted = AdmitCanonicalBodyControl(canonical.owner.constructionRecipes, before); admitted.HasError())
            return Output::Failure(admitted.ErrorValue());
        PushBatch batch;
        for (const auto &contact : frame.contacts) {
            if (const auto result = CollectPush(canonical, *contact.hit, frame.profile, commandLimit, halfExtent, batch); result.HasError())
                return Output::Failure(result.ErrorValue());
        }
        auto &interface = canonical.native.system->GetBodyInterface();
        for (const auto &command : std::span{batch.commands}.first(batch.count)) {
            interface.AddImpulse(command.record->nativeBody, ToNative(command.impulse), ToNativePoint(command.point));
            FoldCanonicalBodyControl(command.record->stateArithmeticControl, before, ReadCanonicalBodyControl());
        }
        return Output::Success(batch.count);
    }
}  // namespace Horo::Physics::Detail
