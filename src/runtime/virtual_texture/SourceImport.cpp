#include "Horo/VirtualTexture/SourceImport.h"

#include "PageMetadata.h"

#include <algorithm>
#include <bit>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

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

        /** @brief Retains the asset in plain messages and identifies one rejected field for structured consumers. */
        Result<ImportPlan> Reject(const Assets::AssetId asset, const ErrorCodeDescriptor &descriptor, const std::string_view field,
                                  const std::string_view reason) {
            auto source = asset.ToString();
            auto error = MakeError(descriptor, source + " " + std::string{reason});
            error.diagnostics.push_back({.code = DiagnosticCode{descriptor.code.Value()},
                                         .message = std::string{reason},
                                         .location = {.source = std::move(source)},
                                         .path = std::string{field}});
            return Result<ImportPlan>::Failure(std::move(error));
        }

        /** @brief V1 admits a single mask channel or four channels for color and normal data. */
        std::optional<PixelFormat> RequiredFormat(const Semantic semantic) noexcept {
            switch (semantic) {
                case Semantic::Mask:
                    return PixelFormat::R8;
                case Semantic::LinearColor:
                case Semantic::SrgbColor:
                case Semantic::TangentNormal:
                    return PixelFormat::Rgba8;
                default:
                    return std::nullopt;
            }
        }

        struct SettingIssue final {
            std::string_view field;
            std::string_view reason;
        };

        /** @brief Validate the full settings domain before any page arithmetic. */
        std::optional<SettingIssue> UnsupportedSetting(const ImportSettings &settings, const TargetProfile &profile) noexcept {
            if (settings.version != ImportSchemaVersion)
                return SettingIssue{"/settings/version", "Use the supported virtual texture import schema."};
            if (!std::has_single_bit(settings.pageSize) || settings.pageSize < Detail::MinimumPageEdge || settings.pageSize > 512)
                return SettingIssue{"/settings/pageSize", "Use a power-of-two page edge from 64 to 512 texels."};
            if (settings.border > settings.pageSize / 2)
                return SettingIssue{"/settings/border", "Limit the border to half the page edge."};
            if (settings.address != AddressMode::Clamp && settings.address != AddressMode::Repeat)
                return SettingIssue{"/settings/address", "Select clamp or repeat addressing."};
            if (settings.mips != MipPolicy::BaseOnly && settings.mips != MipPolicy::FullChain)
                return SettingIssue{"/settings/mips", "Select the base level or a complete mip chain."};
            if (settings.compression != Compression::Raw && (settings.compression != Compression::Lossless || !profile.supportsLossless))
                return SettingIssue{"/settings/compression", "Use raw pages or select a profile supporting lossless compression."};
            return std::nullopt;
        }

        /** @brief Check the decoded image limits before counting pages against the target mip budget. */
        Result<ImportPlan> PlanMipLevels(const ImportRequest &request, const TargetProfile &profile) {
            const std::uint64_t texels = static_cast<std::uint64_t>(request.width) * request.height;
            const auto channels = request.format == PixelFormat::R8 ? 1U : 4U;
            if (std::max(request.width, request.height) > profile.maxDimension)
                return Reject(request.asset, ImportErrors::Capacity, "/profile/maxDimension",
                              "Reduce image dimensions to the target limit.");
            if (texels > profile.maxSourceBytes / channels)
                return Reject(request.asset, ImportErrors::Capacity, "/profile/maxSourceBytes", "Reduce the decoded image size.");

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
                    return Reject(request.asset, ImportErrors::Capacity, "/profile/maxPages", "Reduce the total page count across mips.");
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

        /** @brief Resolve source semantics and target format support before charging the image and mip budgets. */
        Result<ImportPlan> PlanSourceImage(const ImportRequest &request, const TargetProfile &profile) {
            if (const auto issue = UnsupportedSetting(request.settings, profile))
                return Reject(request.asset, ImportErrors::Unsupported, issue->field, issue->reason);
            const auto required = RequiredFormat(request.settings.semantic);
            if (!required)
                return Reject(request.asset, ImportErrors::InvalidSource, "/settings/semantic", "Select a mask, color or normal semantic.");
            if (request.format != *required)
                return Reject(request.asset, ImportErrors::InvalidSource, "/format", "Use R8 for masks and RGBA8 for colors and normals.");

            if ((request.format == PixelFormat::R8 && profile.formats == PageFormats::Rgba8Only) ||
                (request.format == PixelFormat::Rgba8 && profile.formats == PageFormats::R8Only))
                return Reject(request.asset, ImportErrors::Unsupported, "/profile/formats",
                              "Select a target that supports the required channel layout without conversion.");

            return PlanMipLevels(request, profile);
        }
    }  // namespace

    namespace ImportErrors {
        const ErrorCodeDescriptor InvalidSource = Descriptor("vtx.import.invalid_source", "Invalid virtual texture source.",
                                                             "Check the tracked identity, dimensions, format and decoded extent.");
        const ErrorCodeDescriptor Unsupported =
            Descriptor("vtx.import.unsupported", "Unsupported virtual texture settings.", "Select a compatible target profile and schema.");
        const ErrorCodeDescriptor Stale =
            Descriptor("vtx.import.stale", "Virtual texture input was replaced.", "Capture the current source and profile revisions.");
        const ErrorCodeDescriptor Capacity =
            Descriptor("vtx.import.capacity", "Virtual texture budget exceeded.", "Reduce the source size or page count.");
    }  // namespace ImportErrors

    /** @copydoc ValidateImport */
    Result<ImportPlan> ValidateImport(const ImportRequest &request, const std::uint64_t currentSourceRevision,
                                      const TargetProfile &profile) {
        auto plan = Detail::ValidateMetadata(request, currentSourceRevision, profile);
        if (plan.HasError())
            return plan;
        const auto channels = request.format == PixelFormat::R8 ? 1U : 4U;
        if (request.pixels.size() != static_cast<std::uint64_t>(request.width) * request.height * channels)
            return Reject(request.asset, ImportErrors::InvalidSource, "/pixels",
                          "Decoded pixel span must exactly match the tightly packed image.");
        return plan;
    }

    /** @copydoc Detail::ValidateMetadata */
    Result<ImportPlan> Detail::ValidateMetadata(const ImportRequest &request, const std::uint64_t currentSourceRevision,
                                                const TargetProfile &profile) {
        if (!request.asset.IsValid())
            return Reject(request.asset, ImportErrors::InvalidSource, "/asset", "Supply a tracked asset identity.");
        if (!request.sourceRevision)
            return Reject(request.asset, ImportErrors::InvalidSource, "/sourceRevision", "Supply a nonzero source revision.");
        if (!request.width || !request.height)
            return Reject(request.asset, ImportErrors::InvalidSource, request.width ? "/height" : "/width",
                          "Supply an image with positive width and height.");
        if (const auto field = MissingProfileField(profile); !field.empty())
            return Reject(request.asset, ImportErrors::Unsupported, field,
                          "Supply a valid target, revision, format policy and positive limits.");
        if (profile.target != request.target)
            return Reject(request.asset, ImportErrors::Unsupported, "/target", "Select the target named by the captured profile.");
        if (request.sourceRevision != currentSourceRevision)
            return Reject(request.asset, ImportErrors::Stale, "/sourceRevision", "Capture the current source revision.");
        if (request.profileRevision != profile.revision)
            return Reject(request.asset, ImportErrors::Stale, "/profileRevision", "Capture the current target profile revision.");
        return PlanSourceImage(request, profile);
    }
}  // namespace Horo::VirtualTexture
