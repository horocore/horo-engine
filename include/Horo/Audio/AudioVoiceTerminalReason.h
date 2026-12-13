#pragma once

/**
 * @file AudioVoiceTerminalReason.h
 * @brief Shared terminal disposition for voice lifecycle snapshots and callback events.
 */

#include <cstdint>

namespace Horo::Audio {
    /** @brief Final disposition of one admitted voice operation. */
    enum class AudioVoiceTerminalReason : std::uint8_t {
        Finished,
        Stopped,
        Cancelled,
        Failed,
    };
}  // namespace Horo::Audio
