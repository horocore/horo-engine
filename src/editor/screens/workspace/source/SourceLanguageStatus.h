#pragma once

/** @file SourceLanguageStatus.h @brief Source-bound language notices stored by the workspace. */

#include "Horo/Editor/SourceDocumentSnapshot.h"
#include "Horo/Editor/SourceEditingTypes.h"

#include <cstdint>
#include <string>

namespace Horo::Editor {
    /** @brief Hover text associated with the current source and caret. */
    struct SourceLanguageHover final {
        SourceDocumentSnapshot source;
        SourceEditingView view;
        std::string text;
        bool fromScriptModule{};
    };

    /** @brief Available notices for a workspace language request. */
    enum class SourceLanguageStatusKind : std::uint8_t {
        Waiting,
        Refused,
        NoDefinition,
        NoReferences,
        NoDocumentSymbols,
        NoCodeActions,
        NoCompletion,
        NoSymbol,
        ScriptModuleUnavailable
    };

    /** @brief A language request notice only visible on its originating source publication. */
    struct SourceLanguageStatus final {
        SourceDocumentSnapshot source;
        SourceLanguageStatusKind kind{};
    };
}  // namespace Horo::Editor
