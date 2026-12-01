#pragma once

/** @file WorldSourceGeometry.h
 * @brief Checked viewport projection and detached editing of authored streaming source geometry.
 */

#include "Horo/Editor/WorldSourceEdit.h"
#include "Horo/Foundation/Result.h"
#include "Horo/Math/SceneMath.h"
#include "Horo/Math/WorldCoordinate64.h"

#include <array>
#include <cstddef>
#include <span>

namespace Horo::Editor {
    /** @brief Fixed-capacity control-point result with inline storage for viewport draws. */
    class WorldSourceGizmoPointSet final {
    public:
        /** @brief Returns the admitted active prefix. @return Immutable shape control points. */
        [[nodiscard]] std::span<const Math::WorldCoordinate64> Points() const noexcept {
            return {points_.data(), count_};
        }

    private:
        friend Result<WorldSourceGizmoPointSet> WorldSourceGizmoPoints(const PartitionedWorldSource &source);
        std::array<Math::WorldCoordinate64, WorldStreaming::StreamingSourceRangeLimits::MaximumPathPointCount + 1> points_{};
        std::size_t count_{};
    };

    /** @brief Projects canonical shape control points without runtime registration or floating-origin conversion.
     * Sphere: center/radius; box: min/max; frustum: anchor/six plane offsets; path: vertices/half-extent.
     * @param source Authored source. @return Exact bounded handle points or typed geometry/arithmetic failure. */
    [[nodiscard]] Result<WorldSourceGizmoPointSet> WorldSourceGizmoPoints(const PartitionedWorldSource &source);

    /** @brief Applies a viewport handle draft; the workspace command remains the sole publication path.
     * @param source Original authored value. @param handle Index from WorldSourceGizmoPoints.
     * @param position Exact millimeter position, borrowed only for this call. @return Complete valid source draft or typed rejection. */
    [[nodiscard]] Result<PartitionedWorldSource> MoveWorldSourceGizmo(const PartitionedWorldSource &source, std::size_t handle,
                                                                      const Math::WorldCoordinate64 &position);

    /** @brief Converts an exact global point into a bounded, millimeter-resolvable viewport position.
     * @param point Canonical source point, borrowed for this call. @param origin Exact view origin, borrowed for this call.
     * @return Local meters, or Unsupported outside the +/-8000 meter local precision window. */
    [[nodiscard]] Result<Math::Vec3> WorldSourceViewportPoint(const Math::WorldCoordinate64 &point, const Math::WorldCoordinate64 &origin);

    /** @brief Adds a bounded local meter position to an exact global origin without converting absolute coordinates to float.
     * @param origin Exact view origin, borrowed for this call. @param local Local meters, quantized to the nearest millimeter.
     * @return Canonical global point or typed invalid/arithmetic rejection. */
    [[nodiscard]] Result<Math::WorldCoordinate64> WorldSourceViewportGlobal(const Math::WorldCoordinate64 &origin, Math::Vec3 local);
}  // namespace Horo::Editor
