#pragma once

#include "Horo/Runtime/Scene/PhysicsSceneComponents.h"

#include <array>
#include <cstdint>
#include <string_view>
#include <optional>
#include <vector>

namespace Horo::Editor {
    /** @brief Lossless decimal/UUID text retained across invalid edits; parsed only on changes. */
    struct PhysicsInspectorText final {
        std::array<char, 37> bytes{};
        bool valid{true};

        /** @brief Formats a nonzero stable ID without floating-point conversion. */
        static PhysicsInspectorText Decimal(std::uint64_t value);
        /** @brief Preserves bounded identity text for validation by the typed editor. */
        static PhysicsInspectorText Identity(std::string_view value);
    };

    /** @brief One explicit material mapping with no invented project identity. */
    struct PhysicsInspectorMaterialDraft final {
        Runtime::PhysicsColliderMaterialBinding value;
        PhysicsInspectorText slot;
        PhysicsInspectorText asset;
    };

    /** @brief Cached typed collider fields and their lossless identity text. */
    struct PhysicsInspectorColliderDraft final {
        Runtime::ColliderComponent value;
        PhysicsInspectorText bodyObject;
        PhysicsInspectorText bodySlot;
        PhysicsInspectorText profile;
        PhysicsInspectorText shapeAsset;
        PhysicsInspectorText shapePart;
        std::vector<PhysicsInspectorMaterialDraft> materials;
    };

    /** @brief Cached typed endpoint identity text, independent of object names/hierarchy. */
    struct PhysicsInspectorConstraintDraft final {
        Runtime::PhysicsConstraintComponent value;
        PhysicsInspectorText firstObject;
        PhysicsInspectorText firstBody;
        PhysicsInspectorText secondObject;
        PhysicsInspectorText secondBody;
    };

    /** @brief Detached editable values and text; exact owner identity remains private to the session. */
    struct PhysicsInspectorDraft final {
        std::optional<Runtime::RigidBodyComponent> body;
        std::vector<PhysicsInspectorColliderDraft> colliders;
        std::vector<PhysicsInspectorConstraintDraft> constraints;
        bool dirty{};
    };
}  // namespace Horo::Editor
