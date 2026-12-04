#pragma once

/** @file EditorViewportAxisView.h @brief Signed world-axis viewport alignment. */

#include <cstdint>

namespace Horo::Editor {
    /** @brief Signed world-axis viewpoint selected from the viewport compass. */
    enum class EditorViewportAxisView : std::uint8_t {
        PositiveX,
        NegativeX,
        PositiveY,
        NegativeY,
        PositiveZ,
        NegativeZ,
    };
}  // namespace Horo::Editor
