#pragma once

/** @file PhysicsComponentIdentity.h @brief Persistent authored Physics identities and body references. */

#include "Horo/Runtime/Scene/SceneIdentity.h"

#include <compare>
#include <cstdint>

namespace Horo::Runtime {
    /** @brief Non-interchangeable persistent scalar identity used by an authored Physics component schema. */
    template <typename Tag> struct AuthoredPhysicsId final {
        std::uint64_t value{};

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return value != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const AuthoredPhysicsId &) const noexcept = default;
    };

    struct PhysicsComponentIdentityTag;
    struct PhysicsBodySlotIdentityTag;
    struct PhysicsColliderSlotIdentityTag;
    struct PhysicsConstraintSlotIdentityTag;
    struct PhysicsShapeSubresourceIdentityTag;
    using PhysicsComponentId = AuthoredPhysicsId<PhysicsComponentIdentityTag>;
    using PhysicsBodySlotId = AuthoredPhysicsId<PhysicsBodySlotIdentityTag>;
    using PhysicsColliderSlotId = AuthoredPhysicsId<PhysicsColliderSlotIdentityTag>;
    using PhysicsConstraintSlotId = AuthoredPhysicsId<PhysicsConstraintSlotIdentityTag>;
    using PhysicsShapeSubresourceId = AuthoredPhysicsId<PhysicsShapeSubresourceIdentityTag>;

    /** @brief Exact authored body reference; never resolves by hierarchy, display name, or runtime handle. */
    struct PhysicsBodyReference final {
        SceneObjectId object;
        PhysicsBodySlotId body;
        [[nodiscard]] constexpr auto operator<=>(const PhysicsBodyReference &) const noexcept = default;
    };
}  // namespace Horo::Runtime
