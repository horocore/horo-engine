#pragma once

/**
 * @file WorldLayerDescriptor.h
 * @brief Stable authored metadata for one named streaming layer.
 */

#include "Horo/WorldStreaming/WorldStreamingIdentity.h"

#include <compare>
#include <cstdint>
#include <string>

namespace Horo::WorldStreaming {
    /** @brief Authority that owns authored state for one streaming layer. */
    enum class WorldLayerOwnership : std::uint8_t {
        WorldStreaming,
        GameplayScript,
        NetworkReplication,
    };

    /** @brief Versioned behavioral metadata for a streaming layer. */
    enum class WorldLayerFlags : std::uint32_t {
        None = 0,
        Persistent = 1U << 0U,
        Optional = 1U << 1U,
        ServerOnly = 1U << 2U,
        ClientOnly = 1U << 3U,
    };

    /** @brief Combines declared streaming-layer flags. */
    [[nodiscard]] constexpr WorldLayerFlags operator|(const WorldLayerFlags left, const WorldLayerFlags right) noexcept {
        return static_cast<WorldLayerFlags>(static_cast<std::uint32_t>(left) | static_cast<std::uint32_t>(right));
    }

    /** @brief One named layer definition owned by a world-partition descriptor. */
    struct WorldLayerDescriptor final {
        StreamingLayerId id{};           /**< Stable manifest layer identity. */
        std::string name{};              /**< Non-empty owned UTF-8 presentation name. */
        WorldLayerOwnership ownership{}; /**< Authored-state authority. */
        WorldLayerFlags flags{};         /**< Known versioned flags only. */
        float priorityMultiplier{1.0F};  /**< Finite positive scheduling multiplier. */

        [[nodiscard]] auto operator<=>(const WorldLayerDescriptor &) const noexcept = default;
    };
}  // namespace Horo::WorldStreaming
