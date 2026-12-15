#include "AssetBrowserBrowseState.h"

#include "AssetBrowserPath.h"

#include <algorithm>

namespace Horo::Editor {
    /** @copydoc AssetBrowserBrowseState::RefreshVisibleEntries */
    std::vector<std::size_t> AssetBrowserBrowseState::RefreshVisibleEntries(const ContentBrowserDirectory &directory) {
        const ContentBrowserEntryQuery query{
            .name = search.data(),
            .assetType = assetTypeFilter,
            .sortField = sortField,
            .sortDirection = sortDirection,
        };
        auto visible = ProjectContentBrowserEntries(directory, query);
        if (!m_selectedAbsolutePath.empty() && std::ranges::none_of(visible, [&](const std::size_t index) {
            return directory.entries[index].absolutePath == m_selectedAbsolutePath;
        })) {
            m_selectedAbsolutePath.clear();
            m_scrollToSelection = false;
        }
        return visible;
    }

    /** @copydoc AssetBrowserBrowseState::Select */
    void AssetBrowserBrowseState::Select(const std::string_view absolutePath) {
        m_selectedAbsolutePath = IsAbsoluteAssetBrowserPath(absolutePath) ? std::string{absolutePath} : std::string{};
        m_scrollToSelection = false;
    }

    /** @copydoc AssetBrowserBrowseState::RevealSelection */
    void AssetBrowserBrowseState::RevealSelection(const std::string_view absolutePath) {
        if (!IsAbsoluteAssetBrowserPath(absolutePath))
            return;
        m_selectedAbsolutePath = absolutePath;
        search.fill('\0');
        assetTypeFilter.clear();
        m_scrollToSelection = true;
    }

    /** @copydoc AssetBrowserBrowseState::ConsumeReveal */
    bool AssetBrowserBrowseState::ConsumeReveal(const std::string_view absolutePath) noexcept {
        if (!m_scrollToSelection || m_selectedAbsolutePath != absolutePath)
            return false;
        m_scrollToSelection = false;
        return true;
    }
}  // namespace Horo::Editor
