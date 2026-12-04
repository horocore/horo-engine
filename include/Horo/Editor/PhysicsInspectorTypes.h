#pragma once

/** @file PhysicsInspectorTypes.h @brief Detached Physics values for the authored Inspector. */

#include "Horo/Editor/ColliderPresentation.h"
#include "Horo/Runtime/Scene/PhysicsSceneComponents.h"

#include <optional>
#include <vector>

namespace Horo::Editor {
    /** @brief Authored Physics values only; no solver, project lookup or document authority. */
    struct PhysicsInspectorValues final {
        std::optional<Runtime::RigidBodyComponent> body;
        std::vector<Runtime::ColliderComponent> colliders;
        std::vector<Runtime::PhysicsConstraintComponent> constraints;
    };
}  // namespace Horo::Editor
