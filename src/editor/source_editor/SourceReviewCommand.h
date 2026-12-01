#pragma once

/** @file SourceReviewCommand.h @brief Deferred source review requests for the workspace source owner. */

#include "Horo/Editor/SourceDocumentTypes.h"
#include "Horo/Foundation/CancellationToken.h"

#include <memory>
#include <variant>

namespace Horo::Editor {
    struct SourceReviewApplication;

    /** @brief The exact source receipts captured when the workspace requested undo. */
    struct SourceReviewUndoRequest final {
        SourceEditBatch edits;
        SourceDocumentSnapshot draft;
        std::shared_ptr<const SourceFileReviewBatch> fileGroup;
        SourceDocumentSnapshot rename;
        SourceDocumentSnapshot deletion;
    };

    /** @brief One deferred review transaction and the lifetime of the requesting workspace. */
    struct SourceReviewCommand final {
        std::variant<std::monostate, std::shared_ptr<const SourceReviewApplication>, SourceReviewUndoRequest> request;
        CancellationToken lifetime;
    };
}  // namespace Horo::Editor
