#pragma once

/** @file PhysicsInspectorTypes.h @brief Detached Physics values and collider presentation and edit data. */

#include "Horo/Editor/ColliderEditTypes.h"
#include "Horo/Runtime/Scene/PhysicsSceneComponents.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace Horo::Editor {
    /** @brief Authored Physics values only; no solver, project lookup or document authority. */
    struct PhysicsInspectorValues final {
        std::optional<Runtime::RigidBodyComponent> body;
        std::vector<Runtime::ColliderComponent> colliders;
        std::vector<Runtime::PhysicsConstraintComponent> constraints;
    };

    /** @brief Detached authored child projected in its explicit body's space, with no runtime handles. */
    struct ColliderPresentation final {
        ColliderEditTarget target;
        Runtime::PhysicsBodyReference body;
        std::uint64_t generation{};
        Runtime::PhysicsAnalyticCollider shape;
        Math::Transform localTransform;
        Math::Mat4 bodyToWorld{Math::Mat4::Identity()};
        bool editable{};
        bool visible{};
        std::optional<Error> diagnostic; /**< Unsupported asset sources and invalid body transforms remain explicit. */
    };

}  // namespace Horo::Editor
