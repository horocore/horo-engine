#pragma once

/**
 * @file ContentBrowserModel.h
 * @brief Absolute-path directory projection for project asset storage.
 */

#include "ContentBrowserProjection.h"

#include <filesystem>

namespace Horo::Assets {
    class AssetImporterCatalogSnapshot;
    class AssetRegistrySnapshot;
}  // namespace Horo::Assets

namespace Horo::Editor {
    /**
     * @brief Builds a deterministic directory projection from disk folders, asset files, and a registry snapshot.
     * @param absoluteProjectRoot Absolute open-project root.
     * @param requestedAbsoluteDirectory Absolute asset/source directory to display, or empty to select the asset root.
     * @param snapshot Immutable authoritative asset registry snapshot.
     * @return Owned absolute-path directory snapshot. Invalid targets safely fall back to the asset root.
     */
    [[nodiscard]] ContentBrowserDirectory BuildContentBrowserDirectory(
        const std::filesystem::path &absoluteProjectRoot, const std::filesystem::path &requestedAbsoluteDirectory,
        const Assets::AssetRegistrySnapshot &snapshot, const Assets::AssetImporterCatalogSnapshot *importerCatalog = nullptr);

    /**
     * @brief Validates an absolute directory navigation target against an absolute asset root.
     * @param absoluteRoot Canonical absolute asset root.
     * @param absoluteTarget Existing absolute directory candidate.
     * @return True only for the root or a contained non-symlink directory.
     */
    [[nodiscard]] bool IsContentBrowserDirectoryTargetAllowed(const std::filesystem::path &absoluteRoot,
                                                              const std::filesystem::path &absoluteTarget);

    /**
     * @brief Validates navigation inside the project's asset or native-source roots.
     * @param absoluteProjectRoot Absolute open-project root.
     * @param absoluteTarget Existing absolute directory candidate.
     * @return True only for a contained directory in either permitted root.
     */
    [[nodiscard]] bool IsProjectContentBrowserDirectoryTargetAllowed(const std::filesystem::path &absoluteProjectRoot,
                                                                     const std::filesystem::path &absoluteTarget);
}  // namespace Horo::Editor
