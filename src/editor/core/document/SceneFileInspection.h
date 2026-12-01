#pragma once

/**
 * @file SceneFileInspection.h
 * @brief Identity checks over canonical Scene file bytes.
 */

#include "Horo/Foundation/Result.h"
#include "editor/core/document/ScenePersistenceValues.h"

#include <filesystem>
#include <string_view>

namespace Horo::Editor {
    /**
     * @brief Identifies the exact bytes of an existing Scene file.
     * @param bytes Captured or prepared file contents.
     * @return Existing-file identity with size and SHA-256 digest.
     */
    [[nodiscard]] SceneFileFingerprint FingerprintSceneBytes(std::string_view bytes);

    /**
     * @brief Captures the bounded byte identity of a canonical scene without parsing or mutation.
     * @param absoluteProjectRoot Absolute project root that owns the scene.
     * @param absoluteScenePath Absolute project-contained canonical scene path.
     * @return Existing or missing-file fingerprint, or a typed read/path error.
     */
    [[nodiscard]] Result<SceneFileFingerprint> InspectProjectSceneFingerprint(const std::filesystem::path &absoluteProjectRoot,
                                                                              const std::filesystem::path &absoluteScenePath);
}  // namespace Horo::Editor
