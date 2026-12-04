#pragma once

/** @file EditorDocumentRevision.h @brief Identities of committed scene document revisions and states. */

#include <compare>
#include <cstdint>

namespace Horo::Editor {
    /** @brief Monotonic committed revision of a scene document. */
    struct DocumentRevision {
        std::uint64_t value{0};

        [[nodiscard]] constexpr auto operator<=>(const DocumentRevision &) const noexcept = default;
    };

    /** @brief Immutable identity of one committed authored content state. */
    struct DocumentStateId {
        std::uint64_t value{0};

        /** @brief Reports whether this identity denotes a committed document state. */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return value != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const DocumentStateId &) const noexcept = default;
    };
}  // namespace Horo::Editor
