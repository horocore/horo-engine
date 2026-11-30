#pragma once

/** @file LspResultProjection.h @brief Projects wire-protocol messages onto revision-bound language results. */

#include "LanguageResult.h"

#include <string_view>

namespace Horo::Editor::Language {
    struct LspIncoming;
    struct LspMessage;

    inline constexpr std::string_view PublishDiagnosticsMethod = "textDocument/publishDiagnostics";

    /** @brief Validated routing key for a versioned diagnostic notification. */
    struct LspDiagnosticTarget final {
        SourceDocumentId source;
        std::int32_t wireVersion{};
    };

    /** @brief Resolves a provider destination only against the matching current source publication. */
    [[nodiscard]] std::optional<LanguageByteSpan> ResolveLanguageLocation(const SourceDocumentSnapshot &source,
                                                                          const LanguageLocation &location);

    /** @brief Projects a correlated reply or diagnostic publication without opening files or applying edits.
     * @param incoming Message, exact source snapshot and wire version. @param rootUri Host-owned project URI.
     * @return A mapped value, an empty payload for null, or a refusal for stale or malformed data.
     */
    [[nodiscard]] Result<LanguageResult> ProjectLspReply(const LspIncoming &incoming, std::string_view rootUri);

    /** @brief Returns a project-scoped target only when the peer supplies a usable document version. */
    [[nodiscard]] std::optional<LspDiagnosticTarget> ReadLspDiagnosticTarget(const LspMessage &message, std::string_view rootUri);
}  // namespace Horo::Editor::Language
