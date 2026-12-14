#pragma once

/** @file SceneDocumentValidation.h @brief Validation of detached Scene authoring values. */
#include <cstddef>
#include <string_view>

namespace Horo::Runtime {
    struct AudioListenerComponent;
    struct AudioSourceComponent;
    struct CameraComponent;
}  // namespace Horo::Runtime

namespace Horo::Editor {
    inline constexpr std::size_t MaximumSceneObjectNameBytes = 128;

    /**
     * @brief Reports whether a scene object name satisfies the authored document contract.
     * @param name UTF-8 name measured in persisted bytes.
     * @return True when the name is non-empty and fits the bounded document field.
     */
    [[nodiscard]] bool IsValidSceneObjectName(std::string_view name) noexcept;

    /**
     * @brief Reports whether authored camera values satisfy document and runtime conversion constraints.
     * @param camera Camera component value to validate.
     * @return True when projection-specific values and clipping planes are finite and ordered.
     */
    [[nodiscard]] bool IsValidCameraComponent(const Runtime::CameraComponent &camera) noexcept;

    /**
     * @brief Reports whether authored audio source values satisfy document constraints.
     * @param audioSource Audio source component value to validate.
     * @return True when the sound reference, playback defaults, and lifecycle policy are valid.
     */
    [[nodiscard]] bool IsValidAudioSourceComponent(const Runtime::AudioSourceComponent &audioSource) noexcept;
    /** @brief Validates authored listener selection/weight. @param listener Candidate. @return Whether runtime bounds hold. */
    [[nodiscard]] bool IsValidAudioListenerComponent(const Runtime::AudioListenerComponent &listener) noexcept;
}  // namespace Horo::Editor
