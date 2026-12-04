#pragma once

/** @file EntityIdentity.h @brief Generation-checked runtime entity identities. */
#include "Horo/Runtime/Scene/SceneIdentity.h"

#include <compare>
#include <cstdint>

namespace Horo::Runtime {
    /** @brief Generation-checked entity slot identity within one runtime scene. */
    struct EntityId {
        std::uint32_t index{};
        std::uint32_t generation{};

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return generation != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const EntityId &) const noexcept = default;
    };

    /** @brief Complete runtime entity reference including its owning scene domain. */
    struct EntityRef {
        SceneRuntimeId runtime;
        EntityId entity;

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return runtime.IsValid() && entity.IsValid();
        }

        [[nodiscard]] constexpr auto operator<=>(const EntityRef &) const noexcept = default;
    };
}  // namespace Horo::Runtime
