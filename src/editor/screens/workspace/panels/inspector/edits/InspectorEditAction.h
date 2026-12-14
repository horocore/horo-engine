#pragma once

/** @file InspectorEditAction.h @brief Detached actions emitted by Inspector edit sessions. */
#include "Horo/Runtime/Scene/LightComponent.h"
#include "Horo/Scene/SceneObjectId.h"
#include "editor/core/document/SceneObjectTransformUpdate.h"

#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace Horo::Runtime {
    struct AudioListenerComponent;
    struct AudioSourceComponent;
    struct CameraComponent;
    struct CharacterControllerComponent;
    struct TriggerVolumeComponent;
}  // namespace Horo::Runtime

namespace Horo::Editor::InspectorActions {
    /** @brief Requests a new name for the exact edited object. */
    struct RenameObject final {
        SceneSource::SceneObjectId object;
        std::string name;
    };

    /** @brief Replaces the transient transforms for a complete Inspector gesture. */
    struct PreviewTransform final {
        std::vector<SceneObjectTransformUpdate> updates;
    };

    /** @brief Commits the transforms for a complete Inspector gesture. */
    struct CommitTransform final {
        std::vector<SceneObjectTransformUpdate> updates;
    };

    /** @brief Cancels the active transform preview; selection-wide invalidation has no object. */
    struct CancelTransformPreview final {
        std::optional<SceneSource::SceneObjectId> object;
    };

    /** @brief Replaces the transient Light value for the edited object. */
    struct PreviewLight final {
        SceneSource::SceneObjectId object;
        Runtime::LightComponent value;
    };

    /** @brief Cancels the active Light preview; selection-wide invalidation has no object. */
    struct CancelLightPreview final {
        std::optional<SceneSource::SceneObjectId> object;
    };

    /** @brief Commits the validated authored value for one component. */
    template <class Component> struct UpdateComponent final {
        SceneSource::SceneObjectId object;
        Component value;
    };

    using UpdateCamera = UpdateComponent<std::shared_ptr<const Runtime::CameraComponent>>;
    using UpdateLight = UpdateComponent<Runtime::LightComponent>;
    using UpdateTriggerVolume = UpdateComponent<std::shared_ptr<const Runtime::TriggerVolumeComponent>>;
    using UpdateAudioSource = UpdateComponent<std::shared_ptr<const Runtime::AudioSourceComponent>>;
    using UpdateAudioListener = UpdateComponent<std::shared_ptr<const Runtime::AudioListenerComponent>>;

    /** @brief Keeps the accepted Character replacement independent of the mutable Inspector draft. */
    using UpdateCharacter = UpdateComponent<std::shared_ptr<const Runtime::CharacterControllerComponent>>;
}  // namespace Horo::Editor::InspectorActions

namespace Horo::Editor {
    /** @brief At most one action for the workspace to admit; the default emits no edit. */
    using InspectorEditAction =
        std::variant<std::monostate, InspectorActions::RenameObject, InspectorActions::PreviewTransform, InspectorActions::CommitTransform,
                     InspectorActions::CancelTransformPreview, InspectorActions::PreviewLight, InspectorActions::CancelLightPreview,
                     InspectorActions::UpdateCamera, InspectorActions::UpdateLight, InspectorActions::UpdateTriggerVolume,
                     InspectorActions::UpdateAudioSource, InspectorActions::UpdateAudioListener, InspectorActions::UpdateCharacter>;
}  // namespace Horo::Editor
