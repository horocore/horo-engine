#pragma once

/** @file WorldBrowserQuery.h @brief Selection and filtering of a canonical World browser publication. */

#include "Horo/WorldStreaming/WorldStreamingIdentity.h"

#include <compare>
#include <cstdint>
#include <optional>
#include <string>

namespace Horo::Editor {
    /** @brief Authoring working-set filter; never represents runtime residency. */
    enum class WorldBrowserStatus : std::uint8_t {
        All,
        Open,
        Closed,
        Mixed
    };

    /** @brief Bounded presentation query over one exact canonical document publication. */
    struct WorldBrowserQuery final {
        std::string search; /**< UTF-8 substring, ASCII case insensitive; at most 256 bytes. */
        std::optional<WorldStreaming::StreamingLayerId> layer;
        WorldBrowserStatus status{WorldBrowserStatus::All};
        std::uint32_t maximumCells{8192}; /**< Finite output ceiling, at most 65536; overflow rejects the whole query. */
        [[nodiscard]] auto operator<=>(const WorldBrowserQuery &) const noexcept = default;
    };
}  // namespace Horo::Editor
