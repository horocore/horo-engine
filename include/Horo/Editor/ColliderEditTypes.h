#pragma once

/** @file ColliderEditTypes.h @brief Authored collider selection and transform commands shared by Editor surfaces. */

#include "Horo/Math/SceneMath.h"
#include "Horo/Runtime/Scene/PhysicsComponentIdentity.h"
#include "Horo/Scene/SceneObjectId.h"

#include <compare>
#include <cstdint>

namespace Horo::Editor {
    /** @brief Persistent collider contributor identity; array order never identifies a compound child. */
    struct ColliderEditTarget final {
        SceneSource::SceneObjectId object;
        Runtime::PhysicsComponentId component;
        [[nodiscard]] constexpr auto operator<=>(const ColliderEditTarget &) const noexcept = default;
    };

    /** @brief One generation-fenced absolute pose/scale replacement; shape dimensions remain canonical authored values. */
    struct ColliderTransformEdit final {
        ColliderEditTarget target;
        std::uint64_t generation{};
        Math::Transform transform;
    };
}  // namespace Horo::Editor
