#pragma once

/** @file CameraProjection.h @brief Backend-neutral camera projection modes. */

#include <cstdint>

namespace Horo::Runtime {
    /** @brief Projection used to turn view-space camera coordinates into clip space. */
    enum class CameraProjection : std::uint8_t {
        Perspective,
        Orthographic,
    };
}  // namespace Horo::Runtime
