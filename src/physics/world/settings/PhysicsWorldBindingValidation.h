#pragma once
#include "Horo/Physics/PhysicsWorld.h"

#include <cmath>

namespace Horo::Physics::Detail {
    /** @brief The inclusive local cluster bounds the body origin on each axis, including during restore. */
    [[nodiscard]] inline bool FitsWorldOrigin(const Math::Vec3 origin, const float extent) noexcept {
        return Math::IsFinite(origin) && std::abs(origin.x) <= extent && std::abs(origin.y) <= extent && std::abs(origin.z) <= extent;
    }

    /** @brief Reject out-of-cluster placement before reserving native identities or publishing topology. */
    [[nodiscard]] inline Result<void> ValidateWorldOrigin(const PhysicsPose &pose, const PhysicsWorldSettings &settings) {
        if (!FitsWorldOrigin(pose.translation, settings.Values().bounds.localHalfExtentMeters))
            return Result<void>::Failure(
                MakeError(PhysicsErrors::DescriptorInvalid, "Physics body origin exceeds the captured local half-extent."));
        return Result<void>::Success();
    }

    /** @brief Share complete immutable simulation admission between world composition and private native preparation. */
    inline Result<void> ValidateWorldSimulationBinding(const PhysicsWorldSimulationBinding &binding) {
        if (static_cast<bool>(binding.schema) != (binding.generation != 0))
            return Result<void>::Failure(
                MakeError(PhysicsErrors::DescriptorInvalid, "Collision schema owner and generation must be supplied together."));
        return ValidatePhysicsSurfaceWorldBinding(binding.surfaces);
    }
}  // namespace Horo::Physics::Detail
