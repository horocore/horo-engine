#pragma once

/** @file AudioMiddlewareContribution.h
 * @brief Canonical middleware package contribution and inert runtime compatibility checks.
 */

#include "AudioMiddlewareBanks.h"
#include "Horo/Foundation/Sha256.h"

#include <vector>

namespace Horo::Audio::Internal {
    inline constexpr std::size_t MaximumMiddlewareLibraries = 32;

    /** @brief Exact identity of a completed host cook invocation. Digests exclude paths, timestamps and credentials. */
    struct MiddlewareCookProvenance final {
        std::uint64_t tool{};
        std::uint32_t version{};
        MiddlewareDigest executable{};
        MiddlewareDigest projectInputs{}; /**< Includes source bank dependencies. */
        MiddlewareDigest settings{};      /**< Normalized effective recipe and invocation options. */
    };

    /** @brief A package-declared binary for one exact target variant, identified without a path. */
    struct MiddlewareLibrary final {
        Assets::AssetId id;
        std::uint32_t version{};
        std::uint32_t platform{};
        std::uint32_t architecture{};
        MiddlewareDigest content{};
    };

    /** @brief Trusted host inventory for one middleware integration. Cook ignores runtime bindings, epochs and leases. */
    struct MiddlewareContribution final {
        std::uint64_t package{};
        std::uint64_t packageVersion{};
        AudioMiddlewareModel model{};
        MiddlewareBankProfile profile;
        std::uint32_t adapterAbi{};
        std::uint32_t runtimeVersion{};
        std::uint32_t bindingSchema{};
        Assets::AssetId adapterLibrary;
        Assets::AssetId runtimeLibrary;
        MiddlewareCookProvenance cook;
        std::span<const MiddlewareLibrary> libraries;
        MiddlewareBankLoad content;
    };

    /** @brief Owned AMWC version-one bytes and their SHA-256 package cache identity. */
    struct MiddlewareContributionManifest final {
        std::vector<std::uint8_t> bytes;
        Sha256Digest fingerprint;
        bool operator==(const MiddlewareContributionManifest &) const = default;
    };

    /** @brief Only Ready commits a complete contribution. */
    enum class MiddlewareContributionStatus : std::uint8_t {
        InvalidProvenance,
        InvalidLibraries,
        InvalidCatalog,
        Incompatible,
        Ready
    };

    inline constexpr std::size_t MaximumMiddlewareNotices = 64;

    /** @brief Only an explicit host grant for the locked target can permit distribution. */
    enum class MiddlewareRedistribution : std::uint8_t {
        Unknown,
        Prohibited,
        Allowed
    };

    /** @brief Host-verified license or notice file identity without a filesystem path. */
    struct MiddlewareNotice final {
        Assets::AssetId id;
        MiddlewareDigest content{};
    };

    /** @brief Trusted release requirements, independent of runtime lease approval. */
    struct MiddlewareDistributionProfile final {
        Sha256Digest contribution;
        MiddlewareRedistribution rights{};
        std::span<const MiddlewareNotice> required; /**< Empty when the host explicitly requires no notices. */
    };

    /** @brief A mismatched profile cannot establish requirements for this contribution. */
    enum class MiddlewareNoticeStatus : std::uint8_t {
        WrongProfile,
        InvalidInventory,
        Incomplete,
        Complete
    };

    /** @brief Offline evidence only. Missing and changed notice IDs are reported in stable order. */
    struct MiddlewareDistributionReport final {
        MiddlewareContributionStatus contribution{};
        MiddlewareRedistribution rights{};
        MiddlewareNoticeStatus notices{};
        std::vector<Assets::AssetId> missing;
        std::vector<Assets::AssetId> changed;

        /** @brief Check audio requirements only. The package host still owns release approval. */
        [[nodiscard]] bool Ready() const noexcept {
            return contribution == MiddlewareContributionStatus::Ready && rights == MiddlewareRedistribution::Allowed &&
                   notices == MiddlewareNoticeStatus::Complete;
        }
    };

    /** @brief Compare a target inventory and its notice evidence without activating code or banks.
     * @param locked Trusted contribution. @param discovered Current host inventory.
     * @param profile Release rights and required notices for this lock. @param supplied Verified packaged notices.
     * @return Separate compatibility, redistribution and notice results. @throws std::bad_alloc On offline allocation failure.
     */
    [[nodiscard]] MiddlewareDistributionReport CheckMiddlewareDistribution(const MiddlewareContributionManifest &locked,
                                                                           const MiddlewareContribution &discovered,
                                                                           const MiddlewareDistributionProfile &profile,
                                                                           std::span<const MiddlewareNotice> supplied);

    /** @brief Compile verified cook products in stable ID order without loading code or requiring an audio runtime.
     * @param source Borrowed package and target metadata. @param output Assigned only on success.
     * @return Ready or a typed rejection. @throws std::bad_alloc On control-side inventory allocation failure.
     */
    [[nodiscard]] MiddlewareContributionStatus BuildMiddlewareContribution(const MiddlewareContribution &source,
                                                                           MiddlewareContributionManifest &output);
    /** @brief Compare a verified target inventory against its independently trusted package record.
     * @param locked Canonical bytes and fingerprint from the package owner.
     * @param discovered Current host-provided artifacts and versions. No filesystem discovery occurs here.
     * @return Ready only for an exact match. @throws std::bad_alloc On inventory allocation failure.
     */
    [[nodiscard]] MiddlewareContributionStatus CheckMiddlewareContribution(const MiddlewareContributionManifest &locked,
                                                                           const MiddlewareContribution &discovered);
    /** @brief Preflight an event bridge package before publishing the normal transactional bank generation.
     * @param banks Control-owned runtime. @param locked Trusted contribution. @param discovered Current verified lease set.
     * @return Incompatible on a lock mismatch or the ordinary bank load result. @throws std::bad_alloc On inventory allocation failure.
     */
    [[nodiscard]] MiddlewareBankStatus LoadMiddlewareContribution(AudioMiddlewareBanks &banks, const MiddlewareContributionManifest &locked,
                                                                  const MiddlewareContribution &discovered);
}  // namespace Horo::Audio::Internal
