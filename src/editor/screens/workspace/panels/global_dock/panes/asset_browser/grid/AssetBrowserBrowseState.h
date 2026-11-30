#pragma once

#include "editor/screens/workspace/assets/browser/ContentBrowserProjection.h"

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace Horo::Editor {
    /** @brief Owns the visible entry query and selection for one Asset Browser. */
    class AssetBrowserBrowseState {
    public:
        std::array<char, 160> search{};
        std::string assetTypeFilter;
        ContentBrowserSortField sortField{ContentBrowserSortField::Name};
        ContentBrowserSortDirection sortDirection{ContentBrowserSortDirection::Ascending};

        /** @brief Projects the current query and clears a selection hidden by the result.
         * @param directory Immutable current directory snapshot.
         * @return Indices of the visible entries in presentation order. */
        [[nodiscard]] std::vector<std::size_t> RefreshVisibleEntries(const ContentBrowserDirectory &directory);

        /** @brief Selects an absolute path or clears the selection when the path is invalid.
         * @param absolutePath Path of the entry to select. */
        void Select(std::string_view absolutePath);

        /** @brief Selects an absolute path, clears the filters, and requests a single scroll.
         * @param absolutePath Path of the entry to reveal. */
        void RevealSelection(std::string_view absolutePath);

        /** @brief Consumes a pending scroll for the exact selected path.
         * @param absolutePath Path of the entry currently being drawn.
         * @return Whether this entry should scroll into view. */
        [[nodiscard]] bool ConsumeReveal(std::string_view absolutePath) noexcept;

        /** @brief Returns the selected path until the next selection change. */
        [[nodiscard]] std::string_view SelectedPath() const noexcept {
            return m_selectedAbsolutePath;
        }

    private:
        std::string m_selectedAbsolutePath;
        bool m_scrollToSelection{};
    };
}  // namespace Horo::Editor
