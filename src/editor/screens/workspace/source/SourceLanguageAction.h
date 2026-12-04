#pragma once

/** @file SourceLanguageAction.h @brief Owning action against one presented source or language result. */

#include "SourceCodeActionIntent.h"
#include "SourceLanguageIntents.h"

#include <variant>

namespace Horo::Editor {
    /** @brief Carries the captured source evidence for one explicit language action. */
    struct SourceLanguageAction final {
        using Request = std::variant<SourceLanguageIntent, SourceCompletionIntent, SourceReferenceIntent, SourceSymbolIntent,
                                     SourceCodeActionIntent>;
        Request request;
    };
}  // namespace Horo::Editor
