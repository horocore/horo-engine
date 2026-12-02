#pragma once

/**
 * @file PrimitiveMeshType.h
 * @brief Types of procedural mesh supported by built-in scene primitives.
 */

#include <cstdint>

namespace Horo::Runtime {
    /** @brief Procedural mesh generators guaranteed by the core runtime. */
    enum class PrimitiveMeshType : std::uint8_t {
        Box,
        Sphere,
        Capsule,
        Cylinder,
        Cone,
        Plane,
        Quad,
    };
}  // namespace Horo::Runtime
