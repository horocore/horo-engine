#pragma once

/** @file SourceEditingTypes.h @brief Source selection, history state and revision-fenced text edits. */

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace Horo::Editor {
    /** @brief Nonempty half-open byte selection in one exact source document revision. */
    struct SourceContextRange final {
        std::size_t offset{};
        std::size_t length{};
        auto operator<=>(const SourceContextRange &) const = default;
    };

    /** @brief Host-issued editor-view identity, scoped to a project session; zero denotes a non-view edit. */
    struct SourceEditingViewId final {
        std::uint64_t value{};
        auto operator<=>(const SourceEditingViewId &) const = default;
    };

    /** @brief View-local caret/anchor byte offsets and logical scroll position captured around a semantic edit. */
    struct SourceEditingView final {
        std::size_t anchor{};
        std::size_t caret{};
        float scrollLines{};
        SourceEditingViewId viewId{}; /**< History metadata only; never a canonical document selection. */
        auto operator<=>(const SourceEditingView &) const = default;
    };

    /** @brief Why history cannot reach an earlier document state; the host presents this limitation. */
    enum class SourceHistoryBoundary {
        None,
        Evicted,
        OversizedEdit
    };

    /** @brief Bounded history availability for one exact admitted document. */
    struct SourceHistoryState final {
        std::size_t undoEntries{};
        std::size_t redoEntries{};
        std::size_t retainedBytes{};
        SourceHistoryBoundary boundary{SourceHistoryBoundary::None};
    };

    /** @brief Revision-fenced semantic byte-range edit; offsets may not split a UTF-8 scalar or BOM. */
    struct SourceTextEdit final {
        std::uint64_t expectedRevision{};
        std::size_t offset{};
        std::size_t eraseBytes{};
        std::string_view insert; /**< Synchronously borrowed, copied before publication; never retained. */
        std::optional<SourceEditingView> beforeView{};
        std::optional<SourceEditingView> afterView{};
    };
}  // namespace Horo::Editor
