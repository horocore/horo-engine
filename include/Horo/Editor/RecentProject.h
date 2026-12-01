#pragma once

#include "Horo/Application/ProjectCompatibility.h"
#include "Horo/Editor/RecentProjectTypes.h"

#include <filesystem>
#include <vector>

namespace Horo::Editor {

    /**
     * @file RecentProject.h
     * @brief Recent project value types used by HoroEditor startup screens.
     */

    /**
     * @brief Returns true when an entry has the minimum data needed for display and navigation.
     * @param entry Entry to validate.
     * @return True when the name is non-empty and the root path is absolute.
     */
    [[nodiscard]] bool IsDisplayableRecentProject(const RecentProjectEntry &entry) noexcept;

    /**
     * @brief Loads the recent project entries from user local storage (~/.horo/recent_projects.json).
     * @return Vector of valid recent project entries.
     */
    [[nodiscard]] std::vector<RecentProjectEntry> LoadRecentProjectsFromDisk();

    /**
     * @brief Saves the given recent projects vector to user local storage (~/.horo/recent_projects.json).
     * @param projects List of recent project entries to persist.
     * @return True on success, false if writing fails.
     */
    bool SaveRecentProjectsToDisk(const std::vector<RecentProjectEntry> &projects);

    /**
     * @brief Deletes a validated, standalone Horo project directory and its contents.
     * @param root Absolute project root selected by the user after confirmation.
     * @return True when the project directory was removed without filesystem errors.
     */
    bool DeleteRecentProjectFiles(const std::filesystem::path &root);

}  // namespace Horo::Editor
