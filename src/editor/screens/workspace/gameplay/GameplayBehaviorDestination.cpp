#include "editor/screens/workspace/gameplay/GameplayBehaviorDestination.h"

#include "Horo/Foundation/PathUtils.h"
#include "Horo/Foundation/Paths.h"

#include <format>
#include <system_error>

namespace Horo::Editor {
    namespace {
        /** @brief Resolves an existing path where possible and retains the absolute lexical fallback. */
        [[nodiscard]] std::filesystem::path NormalizeAbsolutePath(const std::filesystem::path &path) {
            std::error_code error;
            const auto absolute = std::filesystem::absolute(path, error).lexically_normal();
            if (error)
                return {};
            const auto canonical = std::filesystem::weakly_canonical(absolute, error);
            return error ? absolute : canonical;
        }
    }  // namespace

    /** @copydoc ResolveGameplayBehaviorDestination */
    std::optional<std::filesystem::path> ResolveGameplayBehaviorDestination(const std::filesystem::path &projectRoot,
                                                                            const GameplayBehaviorKind kind,
                                                                            const std::filesystem::path &requestedDirectory) {
        const auto root = NormalizeAbsolutePath(projectRoot);
        const auto assets = ProjectLayout::AssetRoot(root);
        const auto scripts = ProjectLayout::ScriptsRoot(root);
        const auto requested = NormalizeAbsolutePath(requestedDirectory);
        if (kind == GameplayBehaviorKind::Native) {
            const auto destination = root / "source" / "gameplay";
            return Foundation::Paths::HasPathPrefix(root, destination) ? std::optional{destination} : std::nullopt;
        }
        const auto &destination = Foundation::Paths::HasPathPrefix(scripts, requested) ? requested : scripts;
        return Foundation::Paths::HasPathPrefix(assets, destination) ? std::optional{destination} : std::nullopt;
    }

    /** @copydoc ResolveBrowsedLuaBehaviorDestination */
    std::optional<std::filesystem::path> ResolveBrowsedLuaBehaviorDestination(const std::filesystem::path &projectRoot,
                                                                              const std::filesystem::path &chosen) {
        std::error_code error;
        const auto scripts = std::filesystem::weakly_canonical(ProjectLayout::ScriptsRoot(projectRoot), error);
        if (error)
            return std::nullopt;
        const auto destination = std::filesystem::weakly_canonical(chosen, error);
        if (error || !std::filesystem::is_directory(destination, error) || !Foundation::Paths::HasPathPrefix(scripts, destination))
            return std::nullopt;
        return destination;
    }

    /** @copydoc SuggestGameplayBehaviorBaseName */
    std::string SuggestGameplayBehaviorBaseName(const std::filesystem::path &destination, const GameplayBehaviorKind kind) {
        const char *extension = kind == GameplayBehaviorKind::Native ? ".cpp" : ".horo_script";
        std::error_code error;
        for (std::size_t suffix = 0; suffix < 1000; ++suffix) {
            const auto stem = suffix == 0 ? "NewBehavior" : std::format("NewBehavior{}", suffix + 1);
            if (!std::filesystem::exists(destination / (stem + extension), error))
                return stem;
            if (error)
                break;
        }
        return "NewBehavior";
    }
}  // namespace Horo::Editor
