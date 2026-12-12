#include "Horo/VirtualTexture/SourceImport.h"

#include "PageMetadata.h"

#include <algorithm>
#include <bit>
#include <string>
#include <string_view>

namespace Horo::VirtualTexture {
    namespace {
        /** @brief Declares user-facing errors in the import domain. */
        ErrorCodeDescriptor Descriptor(const char *code, const std::string_view summary, const std::string_view hint) {
            return {.domain = ErrorDomainId{"horo.vtx.import"},
                    .code = ErrorCode{code},
                    .defaultSeverity = ErrorSeverity::Error,
                    .summary = summary,
                    .remediationHint = hint,
                    .userActionable = true,
                    .deprecatedBy = std::nullopt};
        }

        /** @brief V1 admits a single mask channel or four channels for color and normal data. */
        bool Compatible(const PixelFormat format, const Semantic semantic) noexcept {
            switch (semantic) {
                case Semantic::Mask:
                    return format == PixelFormat::R8;
                case Semantic::LinearColor:
                case Semantic::SrgbColor:
                case Semantic::TangentNormal:
                    return format == PixelFormat::Rgba8;
                default:
                    return false;
            }
        }

        /** @brief Validate the full settings domain before any page arithmetic. */
        bool Supported(const ImportSettings &settings, const TargetProfile &profile) noexcept {
            return settings.version == ImportSchemaVersion && std::has_single_bit(settings.pageSize) && settings.pageSize >= 64 &&
                   settings.pageSize <= 512 && settings.border <= settings.pageSize / 2 &&
                   (settings.address == AddressMode::Clamp || settings.address == AddressMode::Repeat) &&
                   (settings.mips == MipPolicy::BaseOnly || settings.mips == MipPolicy::FullChain) &&
                   (settings.compression == Compression::Raw ||
                    (settings.compression == Compression::Lossless && profile.supportsLossless));
        }
    }  // namespace

    namespace ImportErrors {
        const ErrorCodeDescriptor InvalidSource = Descriptor("vtx.import.invalid_source", "Invalid virtual texture source.",
                                                             "Check the tracked identity, dimensions, format and decoded extent.");
        const ErrorCodeDescriptor Unsupported = Descriptor("vtx.import.unsupported", "Unsupported virtual texture settings.",
                                                           "Select a compatible target profile and schema.");
        const ErrorCodeDescriptor Stale = Descriptor("vtx.import.stale", "Virtual texture input was replaced.",
                                                     "Capture the current source and profile revisions.");
        const ErrorCodeDescriptor Capacity = Descriptor("vtx.import.capacity", "Virtual texture budget exceeded.",
                                                        "Reduce the source size or page count.");
    }  // namespace ImportErrors

    /** @copydoc ValidateImport */
    Result<ImportPlan> ValidateImport(const ImportRequest &request, const std::uint64_t currentSourceRevision,
                                      const TargetProfile &profile) {
        auto plan = Detail::ValidateMetadata(request, currentSourceRevision, profile);
        if (plan.HasError())
            return plan;
        const auto channels = request.format == PixelFormat::R8 ? 1U : 4U;
        if (request.pixels.size() != static_cast<std::uint64_t>(request.width) * request.height * channels)
            return Result<ImportPlan>::Failure(MakeError(ImportErrors::InvalidSource,
                request.asset.ToString() + " Decoded pixel span must exactly match the tightly packed image."));
        return plan;
    }

    /** @copydoc Detail::ValidateMetadata */
    Result<ImportPlan> Detail::ValidateMetadata(const ImportRequest &request, const std::uint64_t currentSourceRevision,
                                                 const TargetProfile &profile) {
        const auto fail = [&](const ErrorCodeDescriptor &error, const std::string_view reason) {
            return Result<ImportPlan>::Failure(MakeError(error, request.asset.ToString() + " " + std::string(reason)));
        };
        if (!request.asset.IsValid() || request.sourceRevision == 0 || !request.width || !request.height)
            return fail(ImportErrors::InvalidSource, "Expected a tracked revision and non-empty image.");
        if (!profile.target.IsValid() || profile.target != request.target || !profile.revision || !profile.maxDimension ||
            !profile.maxSourceBytes || !profile.maxPages)
            return fail(ImportErrors::Unsupported, "Missing, mismatched or unbounded target profile.");
        if (request.sourceRevision != currentSourceRevision || request.profileRevision != profile.revision)
            return fail(ImportErrors::Stale, "Source or target profile revision changed.");
        if (!Supported(request.settings, profile))
            return fail(ImportErrors::Unsupported, "Check schema, page edge, border, mip, addressing and compression settings.");
        if (!Compatible(request.format, request.settings.semantic))
            return fail(ImportErrors::InvalidSource, "Channel layout is incompatible with the requested semantic.");

        const std::uint64_t texels = static_cast<std::uint64_t>(request.width) * request.height;
        const auto channels = request.format == PixelFormat::R8 ? 1U : 4U;
        if (std::max(request.width, request.height) > profile.maxDimension || texels > profile.maxSourceBytes / channels)
            return fail(ImportErrors::Capacity, "Image dimensions or decoded byte count exceed the target limits.");

        const auto pages = [edge = request.settings.pageSize](const std::uint32_t dimension) -> std::uint64_t {
            return 1U + (dimension - 1U) / edge;
        };
        auto width = request.width;
        auto height = request.height;
        std::uint32_t mipCount{};
        std::uint64_t pageCount{};
        for (;;) {
            const auto levelPages = pages(width) * pages(height);
            if (levelPages > profile.maxPages - pageCount)
                return fail(ImportErrors::Capacity, "The complete mip inventory exceeds the page limit.");
            pageCount += levelPages;
            ++mipCount;
            if (request.settings.mips == MipPolicy::BaseOnly || (width == 1 && height == 1))
                break;
            width = std::max(1U, width / 2);
            height = std::max(1U, height / 2);
        }
        return Result<ImportPlan>::Success({request.asset, request.sourceRevision, profile, request.settings, request.width,
                                            request.height, request.format, mipCount, pageCount});
    }
}  // namespace Horo::VirtualTexture
