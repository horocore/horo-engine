#pragma once
/** @file NetworkInputLimits.h
 * @brief Shared command and acknowledgement bounds independent of gameplay input storage.
 */
#include <cstddef>

namespace Horo::Network {
    /** @brief Maximum pending commands or newly retired sequences in one cumulative receipt. */
    inline constexpr std::size_t MaximumNetworkInputWindow = 256;
    /** @brief Maximum commands encoded in one send or resend. */
    inline constexpr std::size_t MaximumNetworkInputBatch = 16;
    /** @brief Maximum v1 payload bytes, before envelope framing and transport protection. */
    inline constexpr std::size_t MaximumNetworkInputPacketBytes = 81 + 17 * MaximumNetworkInputBatch;

    /** @brief Fixed negotiated bounds in consecutive ticks. No history is constructed by default. */
    struct NetworkInputLimits final {
        std::size_t window{}; /**< Pending client ticks or server lookahead, 1..MaximumNetworkInputWindow. */
        std::size_t batch{};  /**< Frames in one send/resend, 1..min(window, MaximumNetworkInputBatch). */
    };
}  // namespace Horo::Network
