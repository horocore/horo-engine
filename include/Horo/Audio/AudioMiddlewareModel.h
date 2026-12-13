#pragma once

/** @file AudioMiddlewareModel.h
 * @brief Exclusive middleware integration models selected before runtime construction.
 */

#include <cstdint>

namespace Horo::Audio {
    /** @brief Fixed for the runtime generation. Only backend replacement transfers final output ownership. */
    enum class AudioMiddlewareModel : std::uint8_t {
        EventBridge,
        BackendReplacement
    };
}  // namespace Horo::Audio
