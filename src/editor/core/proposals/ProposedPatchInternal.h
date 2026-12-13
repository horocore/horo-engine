#pragma once

#include "Horo/Editor/ProposedChangeSet.h"
#include "Horo/Foundation/Utf8.h"

#include <algorithm>

namespace Horo::Editor::Proposals::PatchDetail {
    /** @brief Counts output bytes for disjoint original-coordinate hunks. An empty selection applies the full file. */
    inline std::size_t SelectedSize(std::size_t bytes, std::span<const TextHunk> hunks,
                                    std::span<const ReviewState> selection = {}) noexcept {
        for (std::size_t index = 0; index < hunks.size(); ++index) {
            if (selection.empty() || selection[index] == ReviewState::Accepted)
                bytes = bytes - hunks[index].before.size() + hunks[index].after.size();
        }
        return bytes;
    }

    /** @brief Admits UTF-8 source text without binary control bytes. */
    inline bool IsProposalText(const std::string_view text) noexcept {
        return IsValidUtf8ScalarSequence(text) && std::ranges::none_of(text, [](const unsigned char byte) {
            return byte == 127 || (byte < 32 && byte != '\t' && byte != '\r' && byte != '\n' && byte != '\f');
        });
    }

    /** @brief Folds ASCII for portable alias detection without altering canonical spellings. */
    inline char Lower(const char character) noexcept {
        return character >= 'A' && character <= 'Z' ? static_cast<char>(character + ('a' - 'A')) : character;
    }

    /** @brief Owns a portable collision key. The workspace owner checks physical filesystem aliases. */
    inline std::string Fold(const std::string_view text) {
        std::string key(text);
        for (auto &character : key)
            character = Lower(character);
        return key;
    }

    /** @brief Compares portable aliases without allocating collision keys. */
    inline bool SamePortablePath(const SourceDocumentId &left, const SourceDocumentId &right) noexcept {
        return std::ranges::equal(left.Value(), right.Value(), {}, Lower, Lower);
    }

    /** @brief Resolves an exact offered source with no fallback or ambiguous selection. */
    inline const SourceDocumentSnapshot *ResolveBase(const SourceDocumentId &path, std::span<const SourceDocumentSnapshot> sources) {
        const SourceDocumentSnapshot *matched{};
        for (const auto &source : sources) {
            const auto identity = source.Identity();
            if (identity.key.kind != DocumentKind::Source || identity.key.source != path)
                continue;
            if (matched)
                return nullptr;
            matched = &source;
        }
        return matched && matched->IsCurrent() ? matched : nullptr;
    }
}  // namespace Horo::Editor::Proposals::PatchDetail
