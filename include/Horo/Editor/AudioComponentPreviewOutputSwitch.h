#pragma once

/** @file AudioComponentPreviewOutputSwitch.h
 * @brief Detached output switch intent for scene audio preview.
 */

#include "Horo/Audio/AudioIdentity.h"

#include <cstdint>

namespace Horo::Editor {
    /** @brief Caller-selected policy for playback on a replacement output. */
    enum class AudioComponentPreviewSwitchPolicy : std::uint8_t {
        Restart,
        Preserve
    };

    /** @brief Explicit intent against the exact active output, resolved in a fresh catalog for its backend. */
    struct AudioComponentPreviewOutputSwitch final {
        Audio::AudioDeviceEpoch source;
        Audio::AudioDefaultDeviceRole targetRole{Audio::AudioDefaultDeviceRole::Multimedia};
        AudioComponentPreviewSwitchPolicy policy{AudioComponentPreviewSwitchPolicy::Preserve};
    };
}  // namespace Horo::Editor
