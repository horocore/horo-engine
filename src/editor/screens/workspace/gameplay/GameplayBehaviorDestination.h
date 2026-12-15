#pragma once

/** @file GameplayBehaviorDestination.h @brief Path and filename defaults for the behavior creation workflow. */
#include "editor/screens/workspace/gameplay/GameplayBehaviorRequest.h"

#include <filesystem>
#include <optional>
#include <string>

namespace Horo::Editor {
    /** @brief Resolves the initial directory for the creation modal.
     * @param projectRoot Active project root.
     * @param kind Requested behavior language.
     * @param requestedDirectory Folder selected in the workspace.
     * @return Project-owned destination, or no destination on failed containment.
     */
    [[nodiscard]] std::optional<std::filesystem::path> ResolveGameplayBehaviorDestination(const std::filesystem::path &projectRoot,
                                                                                          GameplayBehaviorKind kind,
                                                                                          const std::filesystem::path &requestedDirectory);

    /** @brief Admits an existing browsed Lua destination under the project's scripts root.
     * @param projectRoot Active project root. @param chosen Native dialog selection.
     * @return Canonical directory when allowed.
     */
    [[nodiscard]] std::optional<std::filesystem::path> ResolveBrowsedLuaBehaviorDestination(const std::filesystem::path &projectRoot,
                                                                                            const std::filesystem::path &chosen);

    /** @brief Suggests a base name for a new behavior using bounded collision checks.
     * @param destination Native directory. @param kind Requested behavior language.
     * @return First available name or the default name if probing fails.
     */
    [[nodiscard]] std::string SuggestGameplayBehaviorBaseName(const std::filesystem::path &destination, GameplayBehaviorKind kind);
}  // namespace Horo::Editor
