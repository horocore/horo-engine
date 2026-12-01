#pragma once

/** @file InspectorEditAction.h @brief Detached actions emitted by Inspector edit sessions. */
#include "Horo/Runtime/Scene/CharacterSceneComponents.h"
#include "Horo/Runtime/Scene/SceneComponents.h"
#include "Horo/Scene/SceneObjectId.h"
#include "editor/core/document/SceneObjectTransformUpdate.h"

#include <optional>
#include <string>
#include <variant>
#include <vector>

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

    using UpdateCamera = UpdateComponent<Runtime::CameraComponent>;
    using UpdateLight = UpdateComponent<Runtime::LightComponent>;
    using UpdateTriggerVolume = UpdateComponent<Runtime::TriggerVolumeComponent>;
    using UpdateAudioSource = UpdateComponent<Runtime::AudioSourceComponent>;
    using UpdateAudioListener = UpdateComponent<Runtime::AudioListenerComponent>;
    using UpdateCharacter = UpdateComponent<Runtime::CharacterControllerComponent>;
}  // namespace Horo::Editor::InspectorActions

namespace Horo::Editor {
    /** @brief At most one action for the workspace to admit; the default emits no edit. */
    using InspectorEditAction =
        std::variant<std::monostate, InspectorActions::RenameObject, InspectorActions::PreviewTransform, InspectorActions::CommitTransform,
                     InspectorActions::CancelTransformPreview, InspectorActions::PreviewLight, InspectorActions::CancelLightPreview,
                     InspectorActions::UpdateCamera, InspectorActions::UpdateLight, InspectorActions::UpdateTriggerVolume,
                     InspectorActions::UpdateAudioSource, InspectorActions::UpdateAudioListener, InspectorActions::UpdateCharacter>;
}  // namespace Horo::Editor
