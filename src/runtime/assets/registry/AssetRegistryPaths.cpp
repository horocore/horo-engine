#include "AssetRegistryPaths.h"

#include <AssetErrors.h>
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Foundation/Utf8.h"

#include <algorithm>
#include <cctype>

namespace Horo::Assets {
    namespace {
        /** @brief Shares byte-wise case folding between registry publication and source creation checks. */
        char FoldPathByte(char value) noexcept {
            return static_cast<char>(std::tolower(static_cast<unsigned char>(value)));
        }
    }  // namespace

    /** @copydoc HasPortableSourcePathConflict */
    bool HasPortableSourcePathConflict(const AssetRegistrySnapshot &registry, std::string_view sourcePath) noexcept {
        return std::ranges::any_of(registry.Records(), [sourcePath](const AssetRecord &record) {
            return std::ranges::equal(record.sourcePath.String(), sourcePath, {}, FoldPathByte, FoldPathByte);
        });
    }
}  // namespace Horo::Assets

namespace Horo::Assets::Detail {
    namespace {
        /** @brief Classify portable Prefab extensions through an explicit UTF-8 native path conversion. */
        [[nodiscard]] bool IsPrefabSourcePath(const std::string_view sourcePath) {
            const std::filesystem::path path{std::u8string{sourcePath.begin(), sourcePath.end()}};
            return PortableFold(Utf8PathText(path.extension())) == ".prefab";
        }
    }  // namespace

    /** @copydoc PortableFold */
    [[nodiscard]] std::string PortableFold(const std::string_view value) {
        std::string folded{value};
        for (char &character : folded)
            character = FoldPathByte(character);
        return folded;
    }

    /** @copydoc Utf8PathText */
    [[nodiscard]] std::string Utf8PathText(const std::filesystem::path &path) {
        const auto encoded = path.generic_u8string();
        return {encoded.begin(), encoded.end()};
    }

    /** @copydoc HasValidUtf8PathText */
    [[nodiscard]] bool HasValidUtf8PathText(const std::string_view value) {
        return IsValidUtf8ScalarSequence(value) && value.find('\0') == std::string_view::npos;
    }

    /** @copydoc ParseAssetPath */
    [[nodiscard]] Result<ProjectPath> ParseAssetPath(const std::string_view value) {
        if ((!value.starts_with("Assets/") && !value.starts_with("assets/")) || value.size() > 4096 || !HasValidUtf8PathText(value))
            return Result<ProjectPath>::Failure(MakeError(AssetErrors::RootInvalid, "Asset path is outside the project asset root."));
        return ProjectPath::Parse(value);
    }

    /** @copydoc ValidateSourceType */
    [[nodiscard]] Result<void> ValidateSourceType(const ProjectPath &sourcePath, const AssetTypeId &type) {
        if (!HasValidUtf8PathText(sourcePath.String()))
            return Result<void>::Failure(MakeError(AssetErrors::RootInvalid));
        if (constexpr std::string_view kPrefabAssetType = "core.prefab";
            IsPrefabSourcePath(sourcePath.String()) != (type.Value() == kPrefabAssetType))
            return Result<void>::Failure(MakeError(AssetErrors::TypeMismatch));
        return Result<void>::Success();
    }

}  // namespace Horo::Assets::Detail
