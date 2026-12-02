#pragma once

/** @file AssetSourceIdentity.h @brief Exact identity of accepted source bytes. */

#include "Horo/Foundation/Sha256.h"

#include <compare>
#include <cstddef>

namespace Horo::Assets {
    /** @brief Exact source byte identity that distinguishes missing files from existing empty files. */
    struct AssetSourceIdentity final {
        bool exists{};
        std::size_t bytes{};
        Sha256Digest digest;
        auto operator<=>(const AssetSourceIdentity &) const = default;
    };
}  // namespace Horo::Assets
