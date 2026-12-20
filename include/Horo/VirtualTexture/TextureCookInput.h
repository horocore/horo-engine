#pragma once

/**
 * @file TextureCookInput.h
 * @brief Owned generic texture and material inputs for asynchronous page cooks.
 */

#include "Horo/VirtualTexture/PageStore.h"
#include "Horo/VirtualTexture/TextureReference.h"

namespace Horo::VirtualTexture {
    /** @brief Host-selected source and material closure for one nonzero, never-reused operation. */
    struct TextureCookRevision final {
        Assets::AssetId asset;
        std::uint64_t sourceRevision{};
        std::uint64_t operation{};
        Sha256Digest dependencyFingerprint{};
        bool operator==(const TextureCookRevision &) const = default;
    };

    /** @brief Exact level-zero replacement rectangle, tightly packed in the original source format. */
    struct TextureRegionUpdate final {
        std::uint32_t x{}, y{}, width{}, height{};
        std::span<const std::byte> pixels;
    };

    /** @brief Immutable single-source lease. Capture, update and cook are worker operations. */
    class TextureCookInput final {
    public:
        /** @brief Derived projections must be recaptured with new dependency evidence. */
        enum class EditPolicy {
            RegionUpdates,
            RecaptureOnly
        };

        using Lease = std::shared_ptr<const TextureCookInput>;
        TextureCookInput(const TextureCookInput &) = delete;
        TextureCookInput &operator=(const TextureCookInput &) = delete;

        /**
         * @brief Captures one complete validated image without retaining producer memory.
         * @param source Versioned import settings and pixels borrowed only during capture.
         * @param reference Authored material slot selecting the source.
         * @param admitted Host-qualified capability.
         * @param profile Active target limits including the maximum owned pixel bytes per lease.
         * @param revision Current source, operation and canonical dependency evidence.
         * @param cancellation Stop signal checked between copy blocks.
         * @param edits Whether the producer permits independent pixel edits.
         * @return Immutable cook input or a typed rejection before publication.
         */
        [[nodiscard]] static Result<Lease> Capture(const ImportRequest &source, const TextureReference &reference, TextureTier admitted,
                                                   const TargetProfile &profile, const TextureCookRevision &revision,
                                                   const CancellationToken &cancellation = {},
                                                   EditPolicy edits = EditPolicy::RegionUpdates);

        /**
         * @brief Applies one source edit to a private copy. Changed material or import settings require recapture.
         * @param base Exact operation being edited.
         * @param next New source revision and operation with unchanged dependencies.
         * @param region One nonempty rectangle borrowed only for this call.
         * @param cancellation Stop signal for this edit.
         * @return A complete new lease. The base is unchanged on every path.
         */
        [[nodiscard]] Result<Lease> ReplaceRegion(const TextureCookRevision &base, const TextureCookRevision &next,
                                                  TextureRegionUpdate region, const CancellationToken &cancellation = {}) const;

        /** @brief Returns detached evidence for the host's final freshness check. */
        [[nodiscard]] TextureCookRevision Revision() const noexcept {
            return revision_;
        }

        /**
         * @brief Cooks the full pyramid, including mip and border dependencies of any edited texels.
         * @param current Host selection at worker admission.
         * @param profile Current versioned target configuration.
         * @param options Limits, dependency evidence and optional previous generation for verified page reuse.
         * @param cache Host-owned immutable staging cache.
         * @param cancellation Stop signal for this cook.
         * @return Unpublished generation. Recheck operation and profile at the host commit point.
         */
        [[nodiscard]] Result<PageGenerationLease> Cook(const TextureCookRevision &current, const TargetProfile &profile,
                                                       const PageCookOptions &options, const Assets::AssetCookCache &cache,
                                                       const CancellationToken &cancellation = {}) const;

    private:
        TextureCookInput(ImportPlan image, TextureCookRevision revision, EditPolicy edits)
            : image_(std::move(image)), revision_(revision), edits_(edits) {}

        ImportPlan image_;
        TextureCookRevision revision_;
        EditPolicy edits_;
        std::vector<std::byte> pixels_;
    };
}  // namespace Horo::VirtualTexture
