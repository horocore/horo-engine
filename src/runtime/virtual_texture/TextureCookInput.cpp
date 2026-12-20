#include "Horo/VirtualTexture/TextureCookInput.h"

#include <algorithm>
#include <new>
#include <stdexcept>

namespace Horo::VirtualTexture {
    namespace {
        /** @brief Keeps cancellation latency independent of image and row width. */
        bool CopyPixels(std::vector<std::byte> &destination, std::span<const std::byte> source, const CancellationToken &stop) {
            destination.reserve(source.size());
            while (!source.empty()) {
                if (stop.IsCancellationRequested())
                    return false;
                const auto block = source.first(std::min<std::size_t>(source.size(), 65536));
                destination.insert(destination.end(), block.begin(), block.end());
                source = source.subspan(block.size());
            }
            return !stop.IsCancellationRequested();
        }

        /** @brief Require a distinct producer operation and source revision on the exact captured dependency set. */
        bool CompatibleRevision(const TextureCookRevision &current, const TextureCookRevision &base,
                                const TextureCookRevision &next) noexcept {
            return base == current && next.asset == base.asset && next.operation != 0 && next.operation != base.operation &&
                   next.sourceRevision != 0 && next.sourceRevision != base.sourceRevision &&
                   next.dependencyFingerprint == base.dependencyFingerprint;
        }

        /** @brief Bound the region by the captured image before computing its packed byte extent. */
        bool FitsRegion(const ImportPlan &image, const TextureRegionUpdate &region, const std::size_t channels) noexcept {
            return region.width != 0 && region.height != 0 && region.x < image.width && region.y < image.height &&
                   region.width <= image.width - region.x && region.height <= image.height - region.y &&
                   region.pixels.size() == channels * region.width * region.height;
        }
    }  // namespace

    /** @copydoc TextureCookInput::Capture */
    Result<TextureCookInput::Lease> TextureCookInput::Capture(const ImportRequest &source, const TextureReference &reference,
                                                              const TextureTier admitted, const TargetProfile &profile,
                                                              const TextureCookRevision &revision, const CancellationToken &cancellation,
                                                              const EditPolicy edits) try {
        using Return = Result<Lease>;
        if (cancellation.IsCancellationRequested())
            return Return::Failure(MakeError(ExtractionCancelled));
        if (edits != EditPolicy::RegionUpdates && edits != EditPolicy::RecaptureOnly)
            return Return::Failure(MakeError(ImportErrors::Unsupported));
        if (!revision.operation || revision.dependencyFingerprint == Sha256Digest{})
            return Return::Failure(MakeError(ImportErrors::InvalidSource, "Specify producer operation and dependencies."));
        if (revision.asset != source.asset)
            return Return::Failure(MakeError(ImportErrors::Stale));
        auto plan = ResolveTextureReference(reference, &source, revision.sourceRevision, profile, admitted);
        if (plan.HasError())
            return Return::Failure(plan.ErrorValue());
        std::unique_ptr<TextureCookInput> input(new TextureCookInput(std::move(plan).Value(), revision, edits));
        if (!CopyPixels(input->pixels_, source.pixels, cancellation))
            return Return::Failure(MakeError(ExtractionCancelled));
        return Return::Success(Lease(std::move(input)));
    } catch (const std::bad_alloc &) {  // Surface lease allocation limits to the importer.

        return Result<Lease>::Failure(MakeError(ImportErrors::Capacity));
    } catch (const std::length_error &) {
        return Result<Lease>::Failure(MakeError(ImportErrors::Capacity));
    }

    /** @copydoc TextureCookInput::ReplaceRegion */
    Result<TextureCookInput::Lease> TextureCookInput::ReplaceRegion(const TextureCookRevision &base, const TextureCookRevision &next,
                                                                    const TextureRegionUpdate region,
                                                                    const CancellationToken &cancellation) const try {
        using Return = Result<Lease>;
        if (cancellation.IsCancellationRequested())
            return Return::Failure(MakeError(ExtractionCancelled));
        if (!CompatibleRevision(revision_, base, next))
            return Return::Failure(MakeError(ImportErrors::Stale, "Refresh the producer base or recapture changed dependencies."));
        if (edits_ != EditPolicy::RegionUpdates)
            return Return::Failure(MakeError(ImportErrors::Unsupported, "Recapture derived pixels through the original producer."));
        const std::size_t channels = image_.format == PixelFormat::R8 ? 1 : 4;
        if (!FitsRegion(image_, region, channels))
            return Return::Failure(MakeError(ImportErrors::InvalidSource, "Check the edited rectangle and packed byte extent."));

        std::unique_ptr<TextureCookInput> input(new TextureCookInput(image_, next, edits_));
        input->image_.sourceRevision = next.sourceRevision;
        if (!CopyPixels(input->pixels_, pixels_, cancellation))
            return Return::Failure(MakeError(ExtractionCancelled));
        const auto rowBytes = channels * region.width;
        for (std::size_t row = 0; row < region.height; ++row) {
            if (cancellation.IsCancellationRequested())
                return Return::Failure(MakeError(ExtractionCancelled));
            const auto offset = ((region.y + row) * image_.width + region.x) * channels;
            std::ranges::copy(region.pixels.subspan(row * rowBytes, rowBytes), input->pixels_.data() + offset);
        }
        if (cancellation.IsCancellationRequested())
            return Return::Failure(MakeError(ExtractionCancelled));
        return Return::Success(Lease(std::move(input)));
    } catch (const std::bad_alloc &) {  // Preserve the import error domain for copied input.

        return Result<Lease>::Failure(MakeError(ImportErrors::Capacity));
    }

    /** @copydoc TextureCookInput::Cook */
    Result<PageGenerationLease> TextureCookInput::Cook(const TextureCookRevision &current, const TargetProfile &profile,
                                                       const PageCookOptions &options, const Assets::AssetCookCache &cache,
                                                       const CancellationToken &cancellation) const try {
        if (cancellation.IsCancellationRequested())
            return Result<PageGenerationLease>::Failure(MakeError(ExtractionCancelled));
        if (current != revision_ || options.dependencyFingerprint != revision_.dependencyFingerprint || profile != image_.profile)
            return Result<PageGenerationLease>::Failure(MakeError(ImportErrors::Stale));
        const ImportRequest request{image_.asset, image_.sourceRevision, profile.target, profile.revision, image_.settings,
                                    image_.width, image_.height,         image_.format,  pixels_};
        return CookPageGeneration(request, current.sourceRevision, profile, options, cache, cancellation);
    } catch (const std::bad_alloc &) {  // Report generation storage limits before publishing the lease.

        return Result<PageGenerationLease>::Failure(MakeError(ImportErrors::Capacity));
    }
}  // namespace Horo::VirtualTexture
