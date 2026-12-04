#pragma once

#include <filesystem>
#include <string_view>

namespace Horo::Editor {
    /** @brief Checks the absolute path shape before selection or workspace command creation. */
    [[nodiscard]] inline bool IsAbsoluteAssetBrowserPath(const std::string_view path) {
        return !path.empty() && std::filesystem::path{path}.is_absolute();
    }
}  // namespace Horo::Editor
