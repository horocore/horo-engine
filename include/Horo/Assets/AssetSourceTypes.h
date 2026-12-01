#pragma once

/** @file AssetSourceTypes.h @brief Detached source byte identity, capture and publication receipt. */

#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Foundation/Sha256.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace Horo::Assets {
    /** @brief Exact source byte identity; missing differs from an existing empty
     * file. */
    struct AssetSourceIdentity final {
        bool exists{};
        std::size_t bytes{};
        Sha256Digest digest;
        auto operator<=>(const AssetSourceIdentity &) const = default;
    };

    /** @brief One bounded owned source read; no format interpretation or source
     * mutation. */
    struct AssetSourceCapture final {
        AssetSourceIdentity identity;
        std::vector<std::byte> bytes;
    };
    /** @brief Reports irreversible replacement independently from later directory
     * durability failure. */
    enum class AssetSourcePublicationStatus : std::uint8_t {
        Durable,
        ReconciliationRequired
    };

    /** @brief Successful replacement receipt; uncertain durability never marks a
     * document saved. */
    struct AssetSourcePublication final {
        AssetSourcePublicationStatus status{AssetSourcePublicationStatus::ReconciliationRequired};
        AssetSourceIdentity identity;
        std::optional<Error> durabilityError;
    };
}  // namespace Horo::Assets
