#pragma once

/** @file PCGDocumentSessionId.h @brief Identity of one PCG document opening. */

#include "Horo/Assets/AssetId.h"

#include <compare>
#include <cstdint>

namespace Horo::Editor {
    /** @brief Never-reused host incarnation and monotonic document opening generation. */
    struct DocumentSessionId final {
        Assets::AssetId owner;
        std::uint64_t generation{};

        [[nodiscard]] bool IsValid() const noexcept {
            return owner.IsValid() && generation != 0;
        }

        auto operator<=>(const DocumentSessionId &) const = default;
    };
}  // namespace Horo::Editor
