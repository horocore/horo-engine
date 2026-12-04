#pragma once

/** @file SourceLanguageIntents.h @brief User actions against the presented source and language results. */

#include "Horo/Editor/SourceDocumentPublicationFence.h"
#include "Horo/Editor/SourceEditingTypes.h"
#include "Horo/Editor/SourceLanguageRequestKind.h"

#include <cstddef>
#include <memory>

namespace Horo::Editor {
    struct SourceLanguageCompletions;
    struct SourceLanguageReferences;
    struct SourceLanguageSymbols;

    /** @brief UI request fenced to the exact source publication presented when the user chose an action. */
    struct SourceLanguageIntent final {
        SourceDocumentPublicationFence publication;
        SourceLanguageRequestKind kind{};
        SourceEditingView view;
    };

    /** @brief Explicit acceptance of one item from the current presentation. */
    struct SourceCompletionIntent final {
        std::shared_ptr<const SourceLanguageCompletions> result;
        std::size_t index{};
    };

    /** @brief User selection from the currently presented reference results. */
    struct SourceReferenceIntent final {
        std::shared_ptr<const SourceLanguageReferences> result;
        std::size_t index{};
    };

    /** @brief Selection from the published source symbol list. */
    struct SourceSymbolIntent final {
        std::shared_ptr<const SourceLanguageSymbols> result;
        std::size_t index{};
    };
}  // namespace Horo::Editor
