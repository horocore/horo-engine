#pragma once

/** @file SourceLanguageRequest.h @brief Language request identity and correlated source evidence. */

#include "Horo/Editor/SourceDocumentSnapshot.h"
#include "Horo/Editor/SourceLanguageRequestKind.h"

#include <cstdint>

namespace Horo::Editor {
    /** @brief The correlation key scoped to one transport incarnation. Neither field is persisted. */
    struct SourceLanguageRequestId final {
        std::uint64_t session{};
        std::uint64_t request{};
        bool operator==(const SourceLanguageRequestId &) const noexcept = default;
    };

    /** @brief Current document evidence for a reply that passed correlation and revision checks. */
    struct SourceLanguageReply final {
        SourceLanguageRequestKind kind{};
        SourceDocumentSnapshot source;
    };
}  // namespace Horo::Editor
