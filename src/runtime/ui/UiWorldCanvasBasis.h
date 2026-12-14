#pragma once

#include "Horo/Runtime/Ui/UiPresentationReceipt.h"

namespace Horo::Runtime::Ui::Detail {
    /** @brief Keeps presentation admission and ray inversion on the same double-precision Gram matrix. */
    struct UiWorldCanvasBasis final {
        explicit UiWorldCanvasBasis(const UiWorldCanvasProjection &plane) noexcept
            : xx{Dot(plane.horizontalExtent, plane.horizontalExtent)}, xy{Dot(plane.horizontalExtent, plane.verticalExtent)},
              yy{Dot(plane.verticalExtent, plane.verticalExtent)}, determinant{xx * yy - xy * xy} {}

        /** @brief Promote before multiplication so a small perpendicular component survives subtraction. */
        [[nodiscard]] static double Dot(const Math::Vec3 &a, const Math::Vec3 &b) noexcept {
            return static_cast<double>(a.x) * b.x + static_cast<double>(a.y) * b.y + static_cast<double>(a.z) * b.z;
        }

        double xx;
        double xy;
        double yy;
        double determinant;
    };
}  // namespace Horo::Runtime::Ui::Detail
