#pragma once

/** @file ColliderShapeType.h
 * @brief Stable collider shape discriminants shared by primitive metadata and authored scene components.
 */

#include <cstdint>

namespace Horo::Runtime {
    /** @brief Collider shapes guaranteed by the core physics-facing primitive contract. */
    enum class ColliderShapeType : std::uint8_t {
        Box,
        Sphere,
        Capsule,
        StaticPlane,
    };
}  // namespace Horo::Runtime
