#pragma once

/** @file PhysicsVectorLimitsInternal.h
 * @brief Inclusive Euclidean budgets for finite binary32 world coordinates and settings.
 */
#include <algorithm>
#include <array>
#include <functional>

namespace Horo::Physics::Detail {
    /** @brief Subtract the largest squares first so a small lateral excess survives at the limit.
     * @param x First component, widened before subtraction for point differences.
     * @param y Second component.
     * @param z Third component.
     * @param limit Nonnegative finite magnitude bound.
     * @return True when the squared length fits the inclusive budget.
     */
    [[nodiscard]] inline bool WithinMagnitudeLimit(double x, double y, double z, double limit) noexcept {
        std::array squares{x * x, y * y, z * z};
        std::ranges::sort(squares, std::greater{});
        return squares[2] <= (limit * limit - squares[0]) - squares[1];
    }
}  // namespace Horo::Physics::Detail
