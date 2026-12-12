#pragma once

/**
 * @file PageStore.h
 * @brief Immutable virtual texture page inventory backed by generic Assets cook artifacts.
 */

#include "Horo/Assets/AssetCookCache.h"
#include "Horo/VirtualTexture/PageEncoding.h"

#include <memory>
#include <vector>

namespace Horo::VirtualTexture {
    /** @brief Wire version of the root manifest and deterministic page grouping rule. */
    inline constexpr std::uint32_t PageManifestVersion = 1;

    /** @brief Coordinate in the level-zero-first mip pyramid. */
    struct PageCoordinate final {
        std::uint32_t mip{};
        std::uint32_t x{};
        std::uint32_t y{};
        bool operator==(const PageCoordinate &) const = default;
    };

    /** @brief One page in an immutable pack. Offsets are relative to the pack payload. */
    struct PageRange final {
        PageCoordinate coordinate;
        std::size_t pack{};
        std::size_t offset{};
        PageReceipt receipt;
    };

    /** @brief A generic Assets envelope, owned for the lifetime of the generation. */
    struct PageArtifact final {
        Assets::AssetId id;
        Assets::AssetCookCacheKey key;
        Sha256Digest digest;
        std::vector<std::uint8_t> envelope;
        std::size_t payloadBytes{};
    };

    /** @brief Limits and host-captured identity for one synchronous cook. */
    struct PageCookOptions final {
        std::uint32_t pagesPerPack{};       /**< Fixed number of pages except in the final pack. */
        std::size_t maximumRawBytes{};      /**< Total uncompressed page storage, excluding the borrowed source. */
        std::size_t maximumArtifactBytes{}; /**< Aggregate limit on retained root and pack envelopes. */
        Assets::AssetCookLimits limits;     /**< Generic per-source, per-envelope and inventory ceilings. */
        Sha256Digest dependencyFingerprint; /**< Host-canonical project, toolchain and dependency closure. */
    };

    /** @brief Complete generation returned only after every page, pack and the root have passed verification. */
    struct PageGeneration final {
        PageEncoding encoding;
        PageArtifact manifest;
        std::vector<PageArtifact> packs;
        std::vector<PageRange> pages; /**< Canonical order by mip, row and column. */
    };

    /** @brief Immutable ownership retained across asynchronous readers and replacement. */
    using PageGenerationLease = std::shared_ptr<const PageGeneration>;

    /**
     * @brief Builds verified V1 page packs and a manifest without changing the published generation.
     * @param request Immutable source pixels and settings borrowed throughout this worker call.
     * @param currentSourceRevision Current tracked revision at admission.
     * @param profile Immutable target settings.
     * @param options Host limits and input fingerprint.
     * @param cache Host-owned Assets cache. A failed operation may leave unreferenced immutable entries.
     * @param cancellation Stop signal checked between page and cache operations.
     * @return Complete detached generation or typed failure. Only the Assets host may publish it.
     */
    [[nodiscard]] Result<PageGenerationLease> CookPageGeneration(const ImportRequest &request, std::uint64_t currentSourceRevision,
                                                                 const TargetProfile &profile, const PageCookOptions &options,
                                                                 const Assets::AssetCookCache &cache,
                                                                 const CancellationToken &cancellation = {});
}  // namespace Horo::VirtualTexture
