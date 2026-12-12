#pragma once

/** @file LanguageResult.h @brief Revision-bound results and edit plans shared by language providers. */

#include "Horo/Editor/SourceDocumentSnapshot.h"
#include "Horo/Editor/SourceEditingCommand.h"
#include "Horo/Editor/SourceLanguageRequest.h"
#include "Horo/Foundation/Result.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace Horo::Editor::Language {
    /** @brief Half-open byte span in the retained source snapshot. Empty spans are valid. */
    struct LanguageByteSpan final {
        std::size_t start{};
        std::size_t end{};
        auto operator<=>(const LanguageByteSpan &) const = default;
    };

    /** @brief Source coordinate preserved for a navigation target whose text is not yet loaded. */
    struct LanguagePosition final {
        std::uint32_t line{};
        std::uint32_t utf16Column{};
        auto operator<=>(const LanguagePosition &) const = default;
    };

    /** @brief One validated project destination, still requiring native validation before opening. */
    struct LanguageLocation final {
        SourceDocumentId source;
        LanguagePosition start;
        LanguagePosition end;
    };

    /** @brief One explicit navigation to a validated, current source selection. */
    struct LanguageSourceFocus final {
        SourceDocumentSnapshot source;
        LanguageByteSpan selection;
    };

    /** @brief Owned proposed text edit, interpreted only against the enclosing source lease. */
    struct LanguageTextEdit final {
        LanguageByteSpan span;
        std::string replacement;
        bool operator==(const LanguageTextEdit &) const = default;
    };

    /** @brief Sorts edits by range, preserves equal insertion order, and rejects overlap. */
    [[nodiscard]] bool OrderLanguageEdits(std::vector<LanguageTextEdit> &edits);

    /** @brief Diagnostic urgency in protocol order; omitted severity is unspecified. */
    enum class LanguageSeverity {
        Unspecified,
        Error,
        Warning,
        Information,
        Hint
    };

    /** @brief Localizable editor-owned diagnostics. Provider text retains its original wording. */
    enum class LanguageDiagnosticCode {
        ProviderMessage,
        UnknownScriptImportMember
    };

    /** @brief A language diagnostic projected onto the exact source bytes. */
    struct LanguageDiagnostic final {
        LanguageByteSpan span;
        LanguageSeverity severity{};
        std::string message;
        LanguageDiagnosticCode code{LanguageDiagnosticCode::ProviderMessage};
        std::optional<std::size_t> sourceLine{}; /**< One-based logical line reported directly by the diagnostic producer, when known. */
    };

    /** @brief Complete projected diagnostics for one source revision. */
    struct LanguageDiagnostics final {
        std::vector<LanguageDiagnostic> items;
    };

    /** @brief Inert hover text and its optional source selection. */
    struct LanguageHover final {
        std::string text;
        std::optional<LanguageByteSpan> span;
    };

    /** @brief Completion display metadata and optional validated source replacements. */
    struct LanguageCompletionItem final {
        std::string label;
        std::string detail;
        std::string insertText;
        std::vector<LanguageTextEdit> edits;
        std::optional<LanguageByteSpan> primaryEdit; /**< Identifies the main range among the sorted edits. */
        bool operator==(const LanguageCompletionItem &) const = default;
    };

    /** @brief Plans one atomic and undoable completion, including its additional document edits. */
    [[nodiscard]] Result<SourceEditingPlan> PlanLanguageCompletion(const SourceDocumentSnapshot &source, const SourceEditingView &view,
                                                                   const LanguageCompletionItem &item);

    /** @brief Bounded completion candidates and the peer's completeness indicator. */
    struct LanguageCompletions final {
        std::vector<LanguageCompletionItem> items;
        bool incomplete{};
    };

    /** @brief Project-scoped results for definitions or references. */
    struct LanguageNavigation final {
        std::vector<LanguageLocation> targets;
    };

    /** @brief A named symbol and its selection in the requesting document. */
    struct LanguageSymbol final {
        std::string name;
        LanguageByteSpan selection;
    };

    /** @brief Bounded document symbols flattened in server order. */
    struct LanguageSymbols final {
        std::vector<LanguageSymbol> items;
    };

    /** @brief Display title and optional inert, current-document replacements. */
    struct LanguageCodeAction final {
        std::string title;
        std::vector<LanguageTextEdit> edits;
    };

    /** @brief Plans an explicitly accepted current-document action as one undoable edit.
     * @param source Exact publication used to project the edits. @param view Captured editor selection.
     * @param action Inert code-action proposal. @return Owning edit plan or a typed refusal. */
    [[nodiscard]] Result<SourceEditingPlan> PlanLanguageCodeAction(const SourceDocumentSnapshot &source, const SourceEditingView &view,
                                                                   const LanguageCodeAction &action);

    /** @brief Code-action proposals available for explicit review. */
    struct LanguageCodeActions final {
        std::vector<LanguageCodeAction> items;
    };

    /** @brief Typed server rejection for a current document request. */
    struct LanguageServerFailure final {
        std::int32_t code{};
        std::string message;
    };

    using LanguagePayload = std::variant<std::monostate, LanguageDiagnostics, LanguageHover, LanguageCompletions, LanguageNavigation,
                                         LanguageSymbols, LanguageCodeActions, LanguageServerFailure>;

    /** @brief Retains provenance for every feature result and any proposed edits. */
    struct LanguageResult final {
        SourceLanguageReply context;
        LanguagePayload payload;
    };
}  // namespace Horo::Editor::Language
