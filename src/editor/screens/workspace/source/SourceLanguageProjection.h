#pragma once

/** @file SourceLanguageProjection.h @brief Language results with the exact source leases used to present them. */

#include "editor/language/LanguageResult.h"

namespace Horo::Editor {
    /** @brief One result set and the exact presentation that requested it. */
    struct SourceLanguageCompletions final {
        SourceDocumentSnapshot source;
        SourceEditingView view;
        Language::LanguageCompletions completions;
        bool fromScriptModule{};
    };

    /** @brief Project references returned for one exact source publication and selection. */
    struct SourceLanguageReferences final {
        SourceDocumentSnapshot source;
        SourceEditingView view;
        Language::LanguageNavigation navigation;
    };

    /** @brief Symbol list tied to the source bytes used to project its ranges. */
    struct SourceLanguageSymbols final {
        SourceDocumentSnapshot source;
        Language::LanguageSymbols symbols;
    };

    /** @brief Inert code actions for an exact source selection. */
    struct SourceLanguageCodeActions final {
        SourceDocumentSnapshot source;
        SourceEditingView view;
        Language::LanguageCodeActions actions;
    };
}  // namespace Horo::Editor
