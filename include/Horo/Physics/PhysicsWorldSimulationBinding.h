#pragma once

/** @file PhysicsWorldSimulationBinding.h
 * @brief Immutable backend-neutral project policy captured for Physics world activation.
 */

#include "Horo/Physics/SurfaceMaterial.h"

#include <cstdint>
#include <memory>

namespace Horo::Physics {
    class NormalizedCollisionSchema;

    /** @brief Captured immutable project simulation authority retained for the complete world lifetime.
     * @details A null schema with generation zero deliberately keeps simulation filters closed. A supplied schema
     * requires a nonzero authoritative generation. Replacement creates a new detached world; neither the project
     * document nor the installed tables are mutated in place.
     */
    struct PhysicsWorldSimulationBinding final {
        std::shared_ptr<const NormalizedCollisionSchema> schema;
        std::uint64_t generation{};
        PhysicsSurfaceWorldBinding surfaces;
    };
}  // namespace Horo::Physics
