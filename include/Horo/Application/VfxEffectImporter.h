#pragma once

/**
 * @file VfxEffectImporter.h
 * @brief Validates effect source references through the Assets importer contribution contract.
 */

#include "Horo/Application/VfxGraphSource.h"
#include "Horo/Assets/AssetImporter.h"
#include "Horo/Assets/AssetRegistryReadSnapshot.h"

#include <functional>
#include <optional>

namespace Horo::Application {
    /** @brief Reference role declared by an effect source field. */
    enum class EffectReferenceKind : std::uint8_t {
        Material,
        Texture,
        ChildEffect
    };

    /** @brief One authored dependency with a document-relative path and one-based source line. */
    struct EffectImportReference final {
        Assets::AssetId asset;
        EffectReferenceKind kind{};
        std::string field;
        std::uint32_t line{};
    };

    /** @brief Owned result of the format producer's bounded stack or graph decode, prior to registry admission. */
    struct DecodedEffectImport final {
        std::vector<std::uint8_t> editorPayload;
        std::vector<EffectImportReference> references;
        std::optional<EffectGraphSource> graph; /**< Required for graph decoders. Stack decoders leave it empty. */
    };

    /** @brief A catalog strategy pinned to one project publication. Rebuild the contribution on registry replacement. */
    class VfxEffectImporter final : public Assets::IAssetImporter {
    public:
        /** @brief Format-specific source decoder. Returns all reference sites, including repeated uses. */
        using Decoder = std::function<Result<DecodedEffectImport>(const Assets::AssetImportInput &, const CancellationToken &)>;

        /** @brief Pins the exact dependency inventory and decoder used by this contribution.
         * @param registry Immutable project snapshot, retained across worker execution.
         * @param decode Thread-safe format producer. Must honor input lifetime, limits and cancellation.
         * @param catalog Nonempty host signatures require graph topology. Use an empty catalog for stacks.
         */
        VfxEffectImporter(Assets::AssetRegistrySnapshot registry, Decoder decode, std::vector<EffectNodeSchema> catalog = {}) noexcept;

        /** @copydoc Assets::IAssetImporter::Import */
        [[nodiscard]] Result<Assets::PreparedAssetImport> Import(const Assets::AssetImportInput &input,
                                                                 const CancellationToken &cancellation) const override;

    private:
        Assets::AssetRegistrySnapshot registry_;
        Decoder decode_;
        std::vector<EffectNodeSchema> catalog_;
    };
}  // namespace Horo::Application
