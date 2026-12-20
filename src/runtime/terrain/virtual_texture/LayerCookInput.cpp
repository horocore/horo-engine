#include "Horo/TerrainVirtualTexture/LayerCookInput.h"

#include <algorithm>
#include <array>
#include <new>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace Horo::TerrainVirtualTexture {
    namespace {
        namespace Vtx = VirtualTexture;
        using CaptureResult = Result<Vtx::TextureCookInput::Lease>;

        /** @brief Reject incomplete producer evidence and incompatible mask semantics before decoding Terrain bytes. */
        Result<void> ValidateCaptureRequest(const LayerCookInput &input) {
            if (!input.operation || !input.layer.IsValid() || input.materialDependencies == Sha256Digest{})
                return Result<void>::Failure(
                    MakeError(Vtx::ImportErrors::InvalidSource, "Provide a layer, material closure and operation."));
            if (input.settings.semantic != Vtx::Semantic::Mask || input.reference.semantic != Vtx::Semantic::Mask)
                return Result<void>::Failure(MakeError(Vtx::ImportErrors::Unsupported, "Terrain weights require a mask reference."));
            return Result<void>::Success();
        }

        /** @brief Match the complete canonical file, including its integrity trailer, against independent Assets evidence. */
        Result<void> CheckSourceDigest(const LayerCookInput &input, const CancellationToken &stop) {
            Sha256Builder hash;
            auto remaining = input.sourceBytes;
            while (!remaining.empty()) {
                if (stop.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(Vtx::ExtractionCancelled));
                const auto block = remaining.first(std::min<std::size_t>(remaining.size(), 4096));
                if (!hash.Update(block))
                    return Result<void>::Failure(MakeError(Vtx::ImportErrors::Capacity));
                remaining = remaining.subspan(block.size());
            }
            if (hash.Finalize() != input.sourceDigest)
                return Result<void>::Failure(MakeError(Vtx::ImportErrors::Stale, "Refresh the committed Terrain source digest."));
            return Result<void>::Success();
        }

        /** @brief Verify the complete ordered binding before resolving a stable layer into an interleaved weight channel. */
        Result<std::size_t> ResolveChannel(const LayerCookInput &input, const Terrain::TerrainAuthoringSource &source) {
            using Return = Result<std::size_t>;
            if (!source.layers)
                return Return::Failure(MakeError(Vtx::ImportErrors::Unsupported, "The Terrain source has no semantic weight layers."));
            if (source.layers->asset == input.sourceAsset || input.reference.asset == source.layers->asset ||
                input.reference.asset == input.sourceAsset)
                return Return::Failure(
                    MakeError(Vtx::ImportErrors::InvalidSource, "Use distinct Terrain source, layer-set and mask assets."));
            const auto layers = Terrain::DecodeTerrainAuthoringLayerSet(input.layerSetBytes, source.layers->asset, input.configuration);
            if (layers.HasError())
                return Return::Failure(layers.ErrorValue());
            if (ComputeSha256(input.layerSetBytes) != input.layerSetDigest)
                return Return::Failure(MakeError(Vtx::ImportErrors::Stale, "Refresh the Terrain layer-set capture."));
            const auto binding = Terrain::ValidateTerrainAuthoringLayerBinding(source, layers.Value(), input.layerSetDigest);
            if (binding.HasError())
                return Return::Failure(binding.ErrorValue());
            const auto order = std::span{source.layers->order}.first(source.source.layerCount);
            const auto found = std::ranges::find(order, input.layer);
            if (found == order.end())
                return Return::Failure(MakeError(Vtx::ImportErrors::Stale, "The selected layer is absent from the current binding."));
            return Return::Success(static_cast<std::size_t>(found - order.begin()));
        }

        /** @brief Fixed-width V1 closure. Verified file digests cover dataset, revisions, binding order and material identities. */
        Sha256Digest Dependencies(const LayerCookInput &input) {
            constexpr std::string_view schema{"terrain.layer.mask.r8.exact.v1"};
            const std::array<std::span<const std::byte>, 5> fields{std::as_bytes(std::span{schema}),
                                                                   std::as_bytes(std::span{input.sourceDigest.bytes}),
                                                                   std::as_bytes(std::span{input.layerSetDigest.bytes}),
                                                                   std::as_bytes(std::span{input.layer.Bytes()}),
                                                                   std::as_bytes(std::span{input.materialDependencies.bytes})};
            return ComputeSha256Fragments(fields);
        }

        /** @brief Project only the selected channel. No second normalization, blending or implicit precision reduction. */
        CaptureResult Project(const LayerCookInput &input, const Terrain::TerrainCanonicalSource &source, const std::size_t channel,
                              const CancellationToken &stop) {
            const auto count = source.heightsMeters.size();
            if (count > input.profile.maxSourceBytes || std::max(source.width, source.height) > input.profile.maxDimension)
                return CaptureResult::Failure(MakeError(Vtx::ImportErrors::Capacity));
            std::vector<std::byte> mask(count);
            constexpr auto units = 65535U / 255U;
            for (std::size_t sample = 0; sample < count; ++sample) {
                if (sample % 4096 == 0 && stop.IsCancellationRequested())
                    return CaptureResult::Failure(MakeError(Vtx::ExtractionCancelled));
                const auto weight = source.weights[sample * source.layerCount + channel];
                if (weight % units != 0)
                    return CaptureResult::Failure(MakeError(Vtx::ImportErrors::Unsupported,
                                                            "The selected UNORM16 layer cannot be represented exactly by an R8 mask."));
                mask[sample] = static_cast<std::byte>(weight / units);
            }
            const Vtx::TextureCookRevision revision{input.reference.asset, source.revision.Value(), input.operation, Dependencies(input)};
            const Vtx::ImportRequest request{revision.asset,         revision.sourceRevision, input.profile.target,
                                             input.profile.revision, input.settings,          source.width,
                                             source.height,          Vtx::PixelFormat::R8,    mask};
            return Vtx::TextureCookInput::Capture(request, input.reference, input.admitted, input.profile, revision, stop,
                                                  Vtx::TextureCookInput::EditPolicy::RecaptureOnly);
        }
    }  // namespace

    /** @copydoc CaptureLayerMask */
    Result<VirtualTexture::TextureCookInput::Lease> CaptureLayerMask(const LayerCookInput &input,
                                                                     const CancellationToken &cancellation) try {
        if (cancellation.IsCancellationRequested())
            return CaptureResult::Failure(MakeError(Vtx::ExtractionCancelled));
        if (auto valid = ValidateCaptureRequest(input); valid.HasError())
            return CaptureResult::Failure(std::move(valid).ErrorValue());
        const auto decoded = Terrain::DecodeTerrainAuthoringSource(input.sourceBytes, input.sourceAsset,
                                                                   input.configuration.Data().capability, input.limits, cancellation);
        if (decoded.HasError())
            return CaptureResult::Failure(decoded.ErrorValue());
        const auto &source = decoded.Value().source;
        if (source.dataset != input.dataset || source.revision != input.sourceRevision)
            return CaptureResult::Failure(MakeError(Vtx::ImportErrors::Stale, "Refresh the Terrain dataset and source revision."));
        if (std::max(source.width, source.height) > input.configuration.Data().limits.maximumSamplesPerAxis)
            return CaptureResult::Failure(MakeError(Vtx::ImportErrors::Capacity, "The surface exceeds the Terrain sample limit per axis."));
        if (auto match = CheckSourceDigest(input, cancellation); match.HasError())
            return CaptureResult::Failure(match.ErrorValue());
        const auto channel = ResolveChannel(input, decoded.Value());
        if (channel.HasError())
            return CaptureResult::Failure(channel.ErrorValue());
        return Project(input, source, channel.Value(), cancellation);
    } catch (const std::bad_alloc &) {  // Use the virtual texture import error domain.

        return CaptureResult::Failure(MakeError(Vtx::ImportErrors::Capacity));
    } catch (const std::length_error &) {
        return CaptureResult::Failure(MakeError(Vtx::ImportErrors::Capacity));
    }
}  // namespace Horo::TerrainVirtualTexture
