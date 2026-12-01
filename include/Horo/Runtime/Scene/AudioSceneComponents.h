#pragma once

/** @file AudioSceneComponents.h @brief Authored audio emitter and listener values. */

#include "Horo/Audio/AudioSoundReference.h"

#include <compare>
#include <cstdint>

namespace Horo::Runtime {
    /**
     * @brief Backend-neutral authored audio emitter.
     *
     * The reference is persistent Audio-owned data; the playback defaults contain no runtime voice or backend
     * state. An unassigned reference is allowed while an editor creates the component.
     */
    struct AudioSourceComponent {
        Audio::AudioSoundReference sound;
        Audio::AudioSoundPlaybackDefaults playback;
        Audio::AudioSceneLifecyclePolicy sceneLifecycle{Audio::AudioSceneLifecyclePolicy::StopOnUnload};
        bool enabled{true}; /**< Whether runtime audio emission is active. */

        [[nodiscard]] constexpr auto operator<=>(const AudioSourceComponent &) const noexcept = default;
    };

    /** @brief Authored listener attached to an ordinary scene transform; policy never discovers cameras. */
    struct AudioListenerComponent final {
        std::uint32_t view{}; /**< Global (0) or one declared split view (1..16). */
        std::int32_t priority{};
        float weight{1.0F}; /**< Finite positive relative weight for the WeightedAll policy. */
        bool enabled{true};
        [[nodiscard]] constexpr auto operator<=>(const AudioListenerComponent &) const noexcept = default;
    };
}  // namespace Horo::Runtime
