#pragma once

/** @file SequencePackage.h @brief Sequence cooking and loading through the shared assets.horo archive. */

#include "Horo/Assets/AssetArchive.h"
#include "Horo/Cinematic/SequenceAsset.h"

namespace Horo::Cinematic {
    /** @brief Host-owned inputs for one canonical sequence artifact. */
    struct SequencePackageRequest final {
        Assets::AssetId asset;
        AssetCookTargetId target;
        Sha256Digest cacheKey;
        SequenceCookTier tier{SequenceCookTier::Standard};
        std::span<const SequenceAsset> children;
        std::span<const SequenceResolvedReference> media;
    };

    /** @brief Validate the full captured graph and encode one canonical archive member.
     * @param source Exact authored bytes. @param request Cook identity and dependency snapshot.
     * @return Verified envelope input for BuildAssetArchive or the original typed diagnostic. */
    [[nodiscard]] Result<Assets::AssetArchiveInput> CookSequenceMember(std::string_view source, const SequencePackageRequest &request);

    /** @brief Load a bounded sequence from a mounted archive without consulting project source paths.
     * @param archive Mounted content. @param id Expected sequence asset. @param cancellation Host load cancellation.
     * @return Validated immutable sequence or a typed provider, integrity or schema error. */
    [[nodiscard]] Result<SequenceAsset> LoadSequenceMember(const Assets::AssetArchiveProvider &archive, Assets::AssetId id,
                                                           const CancellationToken &cancellation = {});
}  // namespace Horo::Cinematic
