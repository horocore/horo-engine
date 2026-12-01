#pragma once

/** @file AudioComponentPreviewState.h
 * @brief Detached scene audio preview status and output switch intent.
 */

#include "Horo/Assets/AssetId.h"
#include "Horo/Audio/AudioDeviceDiscovery.h"
#include "Horo/Audio/AudioDeviceTiming.h"
#include "Horo/Audio/AudioFrontend.h"
#include "Horo/Foundation/ErrorCode.h"

#include <cstdint>
#include <optional>

namespace Horo::Editor {
    namespace AudioComponentPreviewErrors {
        extern const ErrorCodeDescriptor MissingAsset;
        extern const ErrorCodeDescriptor MissingListener;
        extern const ErrorCodeDescriptor MissingBus;
        extern const ErrorCodeDescriptor ProviderUnavailable;
        extern const ErrorCodeDescriptor Busy;
        extern const ErrorCodeDescriptor Stale;
        extern const ErrorCodeDescriptor UnsupportedSwitch;
    }  // namespace AudioComponentPreviewErrors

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

    /** @brief One accepted switch's observable disposition. */
    enum class AudioComponentPreviewSwitchStatus : std::uint8_t {
        Pending,
        Applied,
        Failed,
        Cancelled
    };

    /** @brief Retained switch receipt. Applied records that the replacement Start ran on its callback. */
    struct AudioComponentPreviewSwitchReceipt final {
        std::uint64_t id{}; /**< Nonzero identity, unique for the application preview owner. */
        AudioComponentPreviewOutputSwitch intent;
        AudioComponentPreviewSwitchStatus status{AudioComponentPreviewSwitchStatus::Pending};
        std::optional<Audio::AudioDeviceEpoch> target; /**< Exact replacement output after activation, if reached. */
        std::optional<Error> failure;
    };

    /** @brief Owned UI status. Active denotes admission to Audio output. */
    struct AudioComponentPreviewSnapshot final {
        Assets::AssetId workspace;
        std::uint64_t revision{};
        std::uint64_t object{};
        std::optional<Audio::AudioFrontendSnapshot> output;
        std::optional<Error> failure;
        std::optional<AudioComponentPreviewSwitchReceipt>
            outputSwitch; /**< Retained until this capture changes or another switch is admitted. */
    };
}  // namespace Horo::Editor
