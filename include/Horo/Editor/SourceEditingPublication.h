#pragma once

/** @file SourceEditingPublication.h @brief An authoritative source snapshot and its history restoration evidence. */

#include "Horo/Editor/SourceDocumentSnapshot.h"
#include "Horo/Editor/SourceEditingTypes.h"

#include <optional>

namespace Horo::Editor {
    /** @brief Authoritative successful publication, with optional originating-view restoration metadata.
     * @details Consume a restoration only once for this snapshot revision and matching live view ID.
     * Errors retain the prior document publication; the host displays them without assuming success.
     */
    struct SourceEditingPublication final {
        SourceDocumentSnapshot snapshot;
        std::optional<SourceEditingView> restoration;
        SourceHistoryState history;
    };
}  // namespace Horo::Editor
