#pragma once

#include "Horo/Physics/CharacterControllerContracts.h"

#include <cmath>

namespace Horo::Character::Detail {
    inline constexpr float GroundSlopeToleranceDegrees = 1.0e-3F;

    /** @brief Keeps small angles measurable even when the dot product rounds to one. */
    [[nodiscard]] inline float GroundSlopeDegrees(const Math::Vec3 normal, const Math::Vec3 up) noexcept {
        return std::atan2(Math::Length(Math::Cross(normal, up)), Math::Dot(normal, up)) * 180.0F / Math::Pi;
    }

    /** @brief Apply one angular tolerance to step, sweep, support and event evidence. A vertical wall cannot support weight. */
    [[nodiscard]] inline bool IsWalkableGroundNormal(const Math::Vec3 normal, const Math::Vec3 up, const float limitDegrees) noexcept {
        return Math::Dot(normal, up) > 0.0F && GroundSlopeDegrees(normal, up) <= limitDegrees + GroundSlopeToleranceDegrees;
    }
}  // namespace Horo::Character::Detail
