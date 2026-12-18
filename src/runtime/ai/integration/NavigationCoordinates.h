#pragma once

/** @file NavigationCoordinates.h @brief Shared lossless conversion between AI global points and Navigation frames. */
#include "Horo/Math/SceneVector.h"
#include "Horo/Math/WorldCoordinate64.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

namespace Horo::AI::Detail {
    /** @brief Rounds an exact provider-local point to millimeters before adding the integer global origin. */
    [[nodiscard]] inline std::optional<Math::WorldCoordinate64> SurfacePoint(std::array<std::int64_t, 3> origin,
                                                                             const Math::Vec3 local) noexcept {
        const std::array axes{local.x, local.y, local.z};
        constexpr auto Minimum = std::numeric_limits<std::int64_t>::min();
        constexpr auto Maximum = std::numeric_limits<std::int64_t>::max();
        constexpr double Lower = static_cast<double>(Minimum);
        for (std::size_t axis = 0; axis < axes.size(); ++axis) {
            const auto millimeters = std::round(static_cast<double>(axes[axis]) * 1000.0);
            if (!std::isfinite(millimeters) || millimeters < Lower || millimeters >= -Lower)
                return std::nullopt;
            const auto offset = static_cast<std::int64_t>(millimeters);
            if ((offset > 0 && origin[axis] > Maximum - offset) || (offset < 0 && origin[axis] < Minimum - offset))
                return std::nullopt;
            origin[axis] += offset;
        }
        return Math::WorldCoordinate64::FromMillimeters(origin[0], origin[1], origin[2]);
    }

    /** @brief Subtracts the exact frame origin before narrowing and refuses points that lose millimeter identity. */
    [[nodiscard]] inline Result<Math::Vec3> NavigationPoint(const Math::WorldCoordinate64 &point, const Math::WorldCoordinate64 &origin) {
        const auto axes = point.Millimeters();
        const auto base = origin.Millimeters();
        const auto meters = [&](const std::size_t axis) {
            const auto high = static_cast<std::uint64_t>(std::max(axes[axis], base[axis]));
            const auto low = static_cast<std::uint64_t>(std::min(axes[axis], base[axis]));
            const auto magnitude = static_cast<float>(static_cast<double>(high - low) / 1000.0);
            return axes[axis] < base[axis] ? -magnitude : magnitude;
        };
        const Math::Vec3 local{meters(0), meters(1), meters(2)};
        if (SurfacePoint(base, local) != point)
            return Result<Math::Vec3>::Failure(MakeError(Math::WorldCoordinateErrors::CoordinateOutOfRange));
        return Result<Math::Vec3>::Success(local);
    }

}  // namespace Horo::AI::Detail
