#pragma once

/** @file SceneObjectPresentation.h @brief Detached editable values and inspection facts for workspace Scene objects. */

#include "Horo/Gameplay/BehaviorComponent.h"
#include "Horo/Math/SceneMath.h"
#include "Horo/Runtime/Scene/AudioSceneComponents.h"
#include "Horo/Runtime/Scene/CameraComponent.h"
#include "Horo/Runtime/Scene/CharacterSceneComponents.h"
#include "Horo/Runtime/Scene/LightComponent.h"
#include "Horo/Runtime/Scene/NavigationSceneComponents.h"
#include "Horo/Runtime/Scene/PhysicsSceneComponents.h"
#include "Horo/Runtime/Scene/TriggerVolumeComponent.h"
#include "Horo/Scene/SceneObjectEditorState.h"
#include "Horo/Scene/SceneObjectId.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Editor {
    enum class SceneObjectKind : std::uint8_t {
        Mesh,
        GameObject,
        Camera,
        Light,
        TriggerVolume,
        AudioSource,
    };

    /** @brief Component fields used by workspace editors and counts for the remaining inspection-only fields. */
    struct SceneObjectComponentProjection final {
        std::optional<Runtime::CameraComponent> camera;
        std::optional<Runtime::LightComponent> light;
        std::optional<Runtime::TriggerVolumeComponent> triggerVolume;
        std::optional<Runtime::AudioSourceComponent> audioSource;
        std::optional<Runtime::AudioListenerComponent> audioListener;
        std::optional<Runtime::NavigationSurfaceComponent> navigationSurface;
        std::optional<Runtime::NavigationRegionComponent> navigationRegion;
        std::optional<Runtime::NavigationModifierComponent> navigationModifier;
        std::optional<Runtime::NavigationLinkComponent> navigationLink;
        std::optional<Runtime::NavigationAgentComponent> navigationAgent;
        std::optional<Runtime::CharacterControllerComponent> characterController;
        std::optional<Runtime::RigidBodyComponent> rigidBody;
        std::vector<Runtime::ColliderComponent> colliders;
        std::vector<Runtime::PhysicsConstraintComponent> physicsConstraints;
        std::vector<Gameplay::BehaviorComponent> behaviors;
        std::size_t gameplayComponentCount{};
        std::size_t navigationSourceCount{};
        bool hasAnimation{};
        bool hasUiCanvas{};
        bool hasAiAgent{};
        bool hasAiController{};

        [[nodiscard]] bool operator==(const SceneObjectComponentProjection &) const noexcept = default;
    };

    /** @brief Read-only presentation projection of one authored scene object. */
    struct SceneObject {
        SceneSource::SceneObjectId id;
        std::optional<SceneSource::SceneObjectId> parent;
        std::string name;
        SceneObjectKind kind{SceneObjectKind::GameObject};
        Math::Transform localTransform;
        SceneObjectComponentProjection components;
        SceneSource::SceneObjectEditorState editorState;
        bool effectivelyVisible{true};
        bool effectivelyLocked{false};
        bool hiddenByParent{false};
        bool lockedByParent{false};
    };
}  // namespace Horo::Editor
