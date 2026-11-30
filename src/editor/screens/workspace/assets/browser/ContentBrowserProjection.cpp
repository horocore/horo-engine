#include "ContentBrowserProjection.h"

#include <algorithm>
#include <cctype>

namespace Horo::Editor {
    namespace {
        /** @brief Searches visible names with the existing byte-wise case folding. */
        [[nodiscard]] bool ContainsCaseInsensitive(const std::string_view text, const std::string_view needle) {
            if (needle.empty())
                return true;
            if (needle.size() > text.size())
                return false;
            return std::ranges::search(text, needle, [](const char left, const char right) {
                return std::tolower(static_cast<unsigned char>(left)) == std::tolower(static_cast<unsigned char>(right));
            }).begin() != text.end();
        }

        /** @brief Orders names case-insensitively with the original spelling as a tie-breaker. */
        [[nodiscard]] int CompareCaseInsensitive(const std::string_view left, const std::string_view right) {
            const auto [leftMismatch, rightMismatch] = std::ranges::mismatch(left, right, [](const char lhs, const char rhs) {
                return std::tolower(static_cast<unsigned char>(lhs)) == std::tolower(static_cast<unsigned char>(rhs));
            });
            if (leftMismatch == left.end() || rightMismatch == right.end()) {
                if (left.size() == right.size())
                    return left.compare(right);
                return left.size() < right.size() ? -1 : 1;
            }
            const auto lhs = std::tolower(static_cast<unsigned char>(*leftMismatch));
            const auto rhs = std::tolower(static_cast<unsigned char>(*rightMismatch));
            return lhs < rhs ? -1 : 1;
        }
    }  // namespace

    /** @copydoc ProjectContentBrowserEntries */
    std::vector<std::size_t> ProjectContentBrowserEntries(const ContentBrowserDirectory &directory, const ContentBrowserEntryQuery &query) {
        std::vector<std::size_t> indices;
        indices.reserve(directory.entries.size());
        for (std::size_t index = 0; index < directory.entries.size(); ++index) {
            const ContentBrowserEntry &entry = directory.entries[index];
            if (!ContainsCaseInsensitive(entry.displayName, query.name))
                continue;
            if (entry.kind == ContentBrowserEntryKind::Asset && !query.assetType.empty() && entry.assetType != query.assetType) {
                continue;
            }
            indices.push_back(index);
        }

        std::ranges::sort(indices, [&directory, &query](const std::size_t leftIndex, const std::size_t rightIndex) {
            const ContentBrowserEntry &left = directory.entries[leftIndex];
            const ContentBrowserEntry &right = directory.entries[rightIndex];
            if (left.kind != right.kind) {
                return left.kind == ContentBrowserEntryKind::Directory;
            }

            int comparison = 0;
            if (query.sortField == ContentBrowserSortField::Type && left.kind == ContentBrowserEntryKind::Asset) {
                comparison = CompareCaseInsensitive(left.assetType, right.assetType);
            }
            if (comparison == 0) {
                comparison = CompareCaseInsensitive(left.displayName, right.displayName);
            }
            if (comparison == 0) {
                comparison = left.absolutePath.compare(right.absolutePath);
            }
            return query.sortDirection == ContentBrowserSortDirection::Ascending ? comparison < 0 : comparison > 0;
        });
        return indices;
    }
}  // namespace Horo::Editor
