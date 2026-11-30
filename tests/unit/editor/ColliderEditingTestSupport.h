#pragma once

#include "Horo/Editor/PhysicsInspector.h"

#include <array>
#include <cstdint>
#include <vector>

namespace Horo::Editor::ColliderEditingTestSupport {
    /** @brief Use explicit fixture asset identities without production defaults. */
    inline Assets::AssetId Asset(const std::uint8_t value) {
        std::array<std::uint8_t, 16> bytes{};
        bytes.back() = value;
        return Assets::AssetId::FromBytes(bytes);
    }

    /** @brief Build a real authored flat compound with a child contributed by another scene object. */
    inline std::vector<SceneSource::SceneObjectSnapshot> Root() {
        SceneSource::SceneObjectSnapshot body{.id = {1}, .name = "Body"};
        body.components.rigidBody = Runtime::RigidBodyComponent{.id = {1}, .body = {10}};
        Runtime::ColliderComponent collider{.id = {2},
                                            .collider = {20},
                                            .body = {{1}, {10}},
                                            .collisionProfile = Physics::CollisionProfileId::FromBytes(Asset(2).Bytes()),
                                            .materials = {{Physics::PhysicsMaterialSlotId::FromValue(1), Asset(3)}}};
        body.components.colliders.push_back(collider);
        SceneSource::SceneObjectSnapshot contributor{.id = {2}, .name = "External contributor"};
        contributor.localTransform.translation = {100, 200, 300};
        collider.id = {3};
        collider.collider = {30};
        collider.localPose.translation = {2, 0, 0};
        contributor.components.colliders.push_back(collider);
        return {body, contributor};
    }
}  // namespace Horo::Editor::ColliderEditingTestSupport
