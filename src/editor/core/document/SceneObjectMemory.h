#pragma once

/** @file SceneObjectMemory.h @brief Estimates owned allocation for detached scene object values. */

#include "Horo/Scene/SceneSourceModel.h"

#include <cstddef>
#include <string>
#include <variant>
#include <vector>

namespace Horo::Editor::SceneDocumentDetail {
    [[nodiscard]] inline std::size_t EstimateBehaviorMemoryBytes(const std::vector<Gameplay::BehaviorComponent> &behaviors) noexcept {
        std::size_t total = behaviors.size() * sizeof(Gameplay::BehaviorComponent);
        for (const Gameplay::BehaviorComponent &behavior : behaviors) {
            total += behavior.typeId.Value().size();
            total += behavior.fields.size() * sizeof(Gameplay::BehaviorField);
            for (const Gameplay::BehaviorField &field : behavior.fields) {
                total += field.name.size();
                if (const auto *text = std::get_if<std::string>(&field.value))
                    total += text->size();
            }
        }
        return total;
    }

    [[nodiscard]] inline std::size_t EstimateNavigationComponentMemoryBytes(
        const SceneSource::SceneObjectComponentSet &components) noexcept {
        const std::size_t surfaceProfiles =
            components.navigationSurface ? components.navigationSurface->profiles.size() * sizeof(Navigation::NavigationAgentProfileId)
                                         : 0U;
        const std::size_t linkProfiles =
            components.navigationLink ? components.navigationLink->profiles.size() * sizeof(Navigation::NavigationAgentProfileId) : 0U;
        return surfaceProfiles + linkProfiles + components.navigationSources.size() * sizeof(Runtime::NavigationSourceComponent);
    }

    [[nodiscard]] inline std::size_t EstimateSerializedComponentMemoryBytes(
        const std::vector<Gameplay::SerializedComponent> &components) noexcept {
        std::size_t bytes = components.size() * sizeof(Gameplay::SerializedComponent);
        for (const Gameplay::SerializedComponent &component : components)
            bytes += component.typeId.Value().size() + component.payload.size();
        return bytes;
    }

    [[nodiscard]] inline std::size_t EstimateSceneObjectOwnedMemoryBytes(const SceneSource::SceneObjectSnapshot &object) noexcept {
        const SceneSource::SceneObjectComponentSet &components = object.components;
        std::size_t bytes = object.name.size() + EstimateBehaviorMemoryBytes(components.behaviors) +
                            EstimateNavigationComponentMemoryBytes(components) +
                            components.colliders.size() * sizeof(Runtime::ColliderComponent) +
                            components.physicsConstraints.size() * sizeof(Runtime::PhysicsConstraintComponent) +
                            EstimateSerializedComponentMemoryBytes(components.gameplayComponents);
        for (const Runtime::ColliderComponent &collider : components.colliders)
            bytes += collider.materials.size() * sizeof(Runtime::PhysicsColliderMaterialBinding);
        return bytes;
    }
}  // namespace Horo::Editor::SceneDocumentDetail
