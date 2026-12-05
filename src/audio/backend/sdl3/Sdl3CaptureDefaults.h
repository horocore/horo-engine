#pragma once

/** @file Sdl3CaptureDefaults.h @brief Control-lane evidence for SDL recording default roles. */

#include "Horo/Audio/AudioDeviceDiscovery.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace Horo::Audio::Backend::Sdl3Detail {
    /** @brief Complete, untruncated name and format used to correlate a recording route with SDL. */
    struct CaptureDefaultRoute final {
        std::string name;
        AudioProcessingFormat format;
        friend bool operator==(const CaptureDefaultRoute &, const CaptureDefaultRoute &) = default;
    };

    /** @brief Collects a unique physical endpoint match without guessing about incomplete SDL evidence. */
    class CaptureDefaultMatch final {
    public:
        /** @brief Accepts one observation. False means the route cannot be resolved from this catalog. */
        [[nodiscard]] bool Observe(const CaptureDefaultRoute &route, const char *nativeName,
                                   const AudioDiscoveredCaptureDevice &device) noexcept {
            if (!nativeName)
                return false;
            if (std::string_view{nativeName} != route.name)
                return true;
            if (!device.preferredFormat)
                return false;
            if (*device.preferredFormat != route.format)
                return true;
            if (device_)
                return false;
            device_ = device.id;
            return true;
        }

        /** @brief Returns the physical endpoint after all observations have been accepted. */
        [[nodiscard]] std::optional<AudioCaptureDeviceId> Device() const noexcept {
            return device_;
        }

    private:
        std::optional<AudioCaptureDeviceId> device_;
    };

#if defined(_WIN32)
    /** @brief Native role evidence. The endpoint ID is private and compares observations during discovery. */
    struct WindowsCaptureDefault final {
        std::wstring endpoint;
        CaptureDefaultRoute route;
        friend bool operator==(const WindowsCaptureDefault &, const WindowsCaptureDefault &) = default;
    };

    using WindowsCaptureDefaults = std::array<std::optional<WindowsCaptureDefault>, 3>;

    /** @brief Observes Console, Multimedia and Communications in order from the native recording inventory.
     * @return Role evidence only for unambiguous active endpoints with supported format and name evidence.
     * @details Audio control lane. Initializes no SDL devices and requests no capture permission.
     */
    [[nodiscard]] WindowsCaptureDefaults ObserveWindowsCaptureDefaults();
#endif
}  // namespace Horo::Audio::Backend::Sdl3Detail
