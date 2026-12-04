#pragma once

/** @file SourceReviewCommand.h @brief Deferred source review requests for the workspace source owner. */

#include "Horo/Foundation/CancellationToken.h"

#include <memory>
#include <variant>

namespace Horo::Editor {
    struct SourceReviewApplication;
    struct SourceReviewUndoRequest;

    /** @brief One deferred review transaction and the lifetime of the requesting workspace. */
    struct SourceReviewCommand final {
        std::variant<std::monostate, std::shared_ptr<const SourceReviewApplication>, std::shared_ptr<const SourceReviewUndoRequest>>
            request;
        CancellationToken lifetime;
    };
}  // namespace Horo::Editor
