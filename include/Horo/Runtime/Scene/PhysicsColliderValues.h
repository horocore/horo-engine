#pragma once

/** @file PhysicsColliderValues.h @brief Shared analytic collider geometry and physical material-slot values. */

#include "Horo/Assets/AssetId.h"
#include "Horo/Math/SceneVector.h"
#include "Horo/Physics/PhysicsFilterIdentity.h"

#include <compare>
#include <variant>

namespace Horo::Runtime {
    /** @brief Body-local analytic box geometry. */
    struct PhysicsBoxCollider final {
        Math::Vec3 halfExtentsMeters{0.5F, 0.5F, 0.5F};
        [[nodiscard]] constexpr bool operator==(const PhysicsBoxCollider &) const noexcept = default;
    };

    /** @brief Body-local analytic sphere geometry. */
    struct PhysicsSphereCollider final {
        float radiusMeters{0.5F};
        [[nodiscard]] constexpr bool operator==(const PhysicsSphereCollider &) const noexcept = default;
    };

    /** @brief Body-local analytic capsule geometry aligned to the canonical vertical axis. */
    struct PhysicsCapsuleCollider final {
        float radiusMeters{0.5F};
        float cylindricalHalfHeightMeters{0.5F};
        [[nodiscard]] constexpr bool operator==(const PhysicsCapsuleCollider &) const noexcept = default;
    };

    /** @brief Infinite analytic plane supported only by explicitly static bodies. */
    struct PhysicsStaticPlaneCollider final {
        Math::Vec3 normal{0.0F, 1.0F, 0.0F};
        float signedDistanceMeters{};
        [[nodiscard]] constexpr bool operator==(const PhysicsStaticPlaneCollider &) const noexcept = default;
    };

    using PhysicsAnalyticCollider =
        std::variant<PhysicsBoxCollider, PhysicsSphereCollider, PhysicsCapsuleCollider, PhysicsStaticPlaneCollider>;

    /** @brief Stable shape material-slot to physical-material asset mapping. */
    struct PhysicsColliderMaterialBinding final {
        Physics::PhysicsMaterialSlotId slot;
        Assets::AssetId material;
        [[nodiscard]] constexpr auto operator<=>(const PhysicsColliderMaterialBinding &) const noexcept = default;
    };
}  // namespace Horo::Runtime
