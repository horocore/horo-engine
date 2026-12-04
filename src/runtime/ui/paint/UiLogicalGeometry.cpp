#include "Horo/Runtime/Ui/UiLogicalGeometry.h"

#include <algorithm>
#include <cmath>

namespace Horo::Runtime::Ui {
    /** @copydoc UiLogicalTransform::IsValid */
    bool UiLogicalTransform::IsValid() const noexcept {
        return std::ranges::all_of(values, [](const float value) {
            return std::isfinite(value);
        });
    }

    /** @copydoc UiLogicalExtent::IsValid */
    bool UiLogicalExtent::IsValid() const noexcept {
        return width >= 0 && height >= 0;
    }

    /** @copydoc UiLogicalRect::IsValid */
    bool UiLogicalRect::IsValid() const noexcept {
        return extent.IsValid();
    }
}  // namespace Horo::Runtime::Ui
