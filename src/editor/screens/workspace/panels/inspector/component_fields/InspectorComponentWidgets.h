#pragma once

/** @file InspectorComponentWidgets.h @brief Immediate-mode field editors for built-in Inspector components. */

#include "Horo/Runtime/Scene/CharacterSceneComponents.h"
#include "Horo/Runtime/Scene/SceneComponents.h"
#include "editor/screens/workspace/panels/inspector/edits/InspectorComponentEdit.h"

#include <cstdint>
#include <optional>
#include <string>

namespace Horo::Editor {
    struct EditorGuiContext;
}

namespace Horo::Editor::InspectorComponentWidgets {
    /** @brief Draws the Camera card. @param camera Borrowed mutable draft. @param context Frame services.
     * @return Card edit, cancellation and removal gestures for the edit session. */
    [[nodiscard]] InspectorCameraEdit DrawCamera(std::optional<Runtime::CameraComponent> &camera, const EditorGuiContext &context);

    /** @brief Draws the Light card. @param light Borrowed mutable draft. @param context Frame services.
     * @return Preview changes and commit, cancel and remove gestures for the edit session. */
    [[nodiscard]] InspectorLightEdit DrawLight(std::optional<Runtime::LightComponent> &light, const EditorGuiContext &context);

    /** @brief Draws the legacy TriggerVolume card. @param volume Borrowed mutable draft. @param context Frame services.
     * @return Card edit, cancellation and removal gestures for the edit session. */
    [[nodiscard]] InspectorTriggerVolumeEdit DrawTriggerVolume(std::optional<Runtime::TriggerVolumeComponent> &volume,
                                                               const EditorGuiContext &context);

    /** @brief Draws the Audio Source card. @param source Borrowed mutable source draft.
     * @param soundIdentity Borrowed, possibly unparseable sound ID text. @param context Frame services.
     * @return Card edit, cancellation and removal gestures for the edit session. */
    [[nodiscard]] InspectorAudioSourceEdit DrawAudioSource(std::optional<Runtime::AudioSourceComponent> &source, std::string &soundIdentity,
                                                           const EditorGuiContext &context);

    /** @brief Draws the Audio Listener card. @param listener Borrowed mutable draft. @param context Frame services.
     * @return Card edit, cancellation and removal gestures for the edit session. */
    [[nodiscard]] InspectorAudioListenerEdit DrawAudioListener(std::optional<Runtime::AudioListenerComponent> &listener,
                                                               const EditorGuiContext &context);

    /** @brief Draws the Character Controller card. @param character Borrowed mutable component draft.
     * @param bindings Borrowed text and validity for stable bindings. @param context Frame services.
     * @param surfaces Borrowed current project catalog or null when unavailable.
     * @return Card changes and commit, cancel and remove gestures for the edit session. */
    [[nodiscard]] InspectorCharacterEdit DrawCharacter(std::optional<Runtime::CharacterControllerComponent> &character,
                                                       InspectorCharacterBindings &bindings, const EditorGuiContext &context,
                                                       const Physics::SurfaceCatalogSnapshot *surfaces);

    /** @brief Frame-scoped view of preview admission and status supplied by the workspace adapter. */
    struct AudioPreviewView {
        bool canStart{};
        bool canStop{};
        const std::string *progress{}; /**< Borrowed localized progress, may be absent. */
        const std::string *failure{};  /**< Borrowed localized failure, takes precedence over progress. */
    };

    /** @brief Explicit intent emitted by the Audio Source preview controls. */
    enum class AudioPreviewAction : std::uint8_t {
        None,
        Start,
        Stop
    };

    /** @brief Draws the preview controls and localized feedback. @param preview Current admission and status.
     * @param context Frame services. @return The preview action requested in this frame, if any. */
    [[nodiscard]] AudioPreviewAction DrawAudioPreview(AudioPreviewView preview, const EditorGuiContext &context);
}  // namespace Horo::Editor::InspectorComponentWidgets
