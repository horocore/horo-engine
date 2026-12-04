#include "SceneDocumentValidation.h"

#include "Horo/Audio/AudioSpatialModel.h"
#include "Horo/Math/SceneMath.h"
#include "Horo/Runtime/Scene/SceneComponents.h"

#include <cmath>

namespace Horo::Editor {
    /** @copydoc IsValidSceneObjectName */
    bool IsValidSceneObjectName(const std::string_view name) noexcept {
        return !name.empty() && name.size() <= MaximumSceneObjectNameBytes;
    }

    /** @copydoc IsValidCameraComponent */
    bool IsValidCameraComponent(const Runtime::CameraComponent &camera) noexcept {
        using enum Runtime::CameraProjection;
        const bool projectionValid = camera.projection == Perspective || camera.projection == Orthographic;
        if (const bool commonValuesValid = std::isfinite(camera.verticalFieldOfViewRadians) && std::isfinite(camera.orthographicHeight) &&
                                           std::isfinite(camera.nearPlane) && std::isfinite(camera.farPlane) && camera.nearPlane > 0.0F &&
                                           camera.farPlane > camera.nearPlane;
            !projectionValid || !commonValuesValid)
            return false;
        if (camera.projection == Perspective) {
            return camera.verticalFieldOfViewRadians > 0.0F && camera.verticalFieldOfViewRadians < Math::Pi;
        }
        return camera.orthographicHeight > 0.0F;
    }

    /** @copydoc IsValidAudioListenerComponent */
    bool IsValidAudioListenerComponent(const Runtime::AudioListenerComponent &listener) noexcept {
        return listener.view <= Audio::MaximumSpatialAudioViews && std::isfinite(listener.weight) && listener.weight > 0.0F;
    }

    /** @copydoc IsValidAudioSourceComponent */
    bool IsValidAudioSourceComponent(const Runtime::AudioSourceComponent &audioSource) noexcept {
        return Audio::ValidateAudioSoundReference(audioSource.sound).HasValue() &&
               Audio::ValidateAudioSoundPlaybackDefaults(audioSource.playback).HasValue() &&
               Audio::ValidateAudioSceneLifecyclePolicy(audioSource.sceneLifecycle).HasValue();
    }
}  // namespace Horo::Editor
