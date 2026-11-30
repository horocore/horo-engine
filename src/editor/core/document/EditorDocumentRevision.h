#pragma once

/** @file EditorDocumentRevision.h @brief Identity of a committed scene document revision. */

#include <compare>
#include <cstdint>

namespace Horo::Editor {
    /** @brief Monotonic committed revision of a scene document. */
    struct DocumentRevision {
        std::uint64_t value{0};

        [[nodiscard]] constexpr auto operator<=>(const DocumentRevision &) const noexcept = default;
    };
}  // namespace Horo::Editor
