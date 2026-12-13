#pragma once

/** @file LayerCookInput.h
 * @brief Worker-only adapter from committed Terrain layer weights to immutable virtual texture masks.
 */

#include "Horo/Terrain/TerrainAuthoringSourceCodec.h"
#include "Horo/VirtualTexture/TextureCookInput.h"

namespace Horo::TerrainVirtualTexture {
    /** @brief Exact committed source and semantic layer selection. Byte spans are borrowed only during capture. */
    struct LayerCookInput final {
        std::span<const std::byte> sourceBytes;
        Assets::AssetId sourceAsset;
        Terrain::TerrainDatasetId dataset;
        Terrain::TerrainSourceRevision sourceRevision;
        Sha256Digest sourceDigest; /**< SHA-256 from the current Assets capture, including all canonical source channels. */
        std::span<const std::byte> layerSetBytes;
        Sha256Digest layerSetDigest; /**< Independent current layer-set asset digest. */
        Terrain::TerrainLayerId layer;
        Sha256Digest materialDependencies; /**< Host closure covering project, toolchain, material generations and sampling intent. */
        Terrain::TerrainConfigurationSnapshot configuration;
        Terrain::TerrainAuthoringCodecLimits limits;
        VirtualTexture::TextureReference reference; /**< Host-selected derived mask asset, distinct from Terrain sources. */
        VirtualTexture::ImportSettings settings;
        VirtualTexture::TextureTier admitted;
        VirtualTexture::TargetProfile profile;
        std::uint64_t operation{}; /**< Host-assigned nonzero, never-reused operation for final publication checks. */
    };

    /**
     * @brief Captures one complete, exactly representable UNORM16 layer as an R8 mask without retaining Terrain state.
     * @param input Immutable canonical bytes, independent owner evidence and qualified texture settings.
     * @param cancellation Stop signal observed while validating and projecting the source.
     * @return Detached lease or typed rejection. Recapture after edits and recheck the selected revision before adoption.
     */
    [[nodiscard]] Result<VirtualTexture::TextureCookInput::Lease> CaptureLayerMask(const LayerCookInput &input,
                                                                                   const CancellationToken &cancellation = {});
}  // namespace Horo::TerrainVirtualTexture
