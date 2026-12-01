#pragma once

/** @file SourceDocumentLimits.h @brief Source document reservations for admitted text, buffers and edit history. */

#include <cstddef>

namespace Horo::Editor {
    /** @brief Finite owner reservations. Detached readers retain their own snapshot leases. */
    struct SourceDocumentLimits final {
        std::size_t maximumDocumentBytes{8 * 1024 * 1024};
        std::size_t maximumResidentBytes{64 * 1024 * 1024}; /**< Owner text/base bytes, including replacement overlap. */
        std::size_t maximumDocuments{64};
        std::size_t maximumHistoryBytes{2 * 1024 * 1024}; /**< Per document; oversized edits clear history. */
        std::size_t maximumHistoryEntries{256};
    };
}  // namespace Horo::Editor
