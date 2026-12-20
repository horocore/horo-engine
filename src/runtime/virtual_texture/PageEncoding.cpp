#include "Horo/VirtualTexture/PageEncoding.h"

#include "PageStorage.h"

#include <algorithm>
#include <array>
#include <miniz.h>
#include <string_view>

namespace Horo::VirtualTexture {
    const ErrorCodeDescriptor PageEncodingFailed{.domain = ErrorDomainId{"horo.vtx.cook"},
                                                 .code = ErrorCode{"vtx.cook.encoding_failed"},
                                                 .defaultSeverity = ErrorSeverity::Error,
                                                 .summary = "Virtual texture page encoding failed.",
                                                 .remediationHint = "Check available memory and the selected codec.",
                                                 .deprecatedBy = std::nullopt};
    const ErrorCodeDescriptor PageIntegrityFailed{.domain = ErrorDomainId{"horo.vtx.cook"},
                                                  .code = ErrorCode{"vtx.cook.integrity_failed"},
                                                  .defaultSeverity = ErrorSeverity::Error,
                                                  .summary = "Virtual texture page failed verification.",
                                                  .remediationHint = "Discard staged bytes and rebuild from the tracked source.",
                                                  .deprecatedBy = std::nullopt};

    namespace {
        constexpr int CompressionLevel = 6;
        constexpr std::string_view DeflateTool = "miniz/" MZ_VERSION;
        constexpr std::string_view RawTool = "raw/1";

        /** @brief Canonical little-endian fields followed by the exact target and the selected tool identifier. */
        Sha256Digest EffectiveSettings(const ImportRequest &request, const TargetProfile &profile, const PageCodec codec) noexcept {
            const auto &settings = request.settings;
            const auto tool = codec == PageCodec::Raw ? RawTool : DeflateTool;
            const std::string_view target = profile.target.Value();
            // Only sRGB reductions changed in extraction algorithm 2. Preserve keys for unaffected images.
            const bool reducesSrgb = settings.semantic == Semantic::SrgbColor && settings.mips == MipPolicy::FullChain &&
                                     (request.width > 1 || request.height > 1);
            // Keep the original capability word for targets accepting both pixel formats.
            const auto capabilities = (static_cast<std::uint64_t>(profile.formats) << 1U) | profile.supportsLossless;
            const std::array<std::uint64_t, 19> fields{reducesSrgb ? 2U : 1U,
                                                       settings.version,
                                                       settings.pageSize,
                                                       settings.border,
                                                       static_cast<std::uint64_t>(settings.mips),
                                                       static_cast<std::uint64_t>(settings.semantic),
                                                       static_cast<std::uint64_t>(settings.address),
                                                       static_cast<std::uint64_t>(request.format),
                                                       request.width,
                                                       request.height,
                                                       request.sourceRevision,
                                                       profile.revision,
                                                       profile.maxDimension,
                                                       profile.maxSourceBytes,
                                                       profile.maxPages,
                                                       capabilities,
                                                       static_cast<std::uint64_t>(codec),
                                                       codec == PageCodec::Raw ? 0U : CompressionLevel,
                                                       target.size()};
            std::array<std::byte, fields.size() * 8> bytes{};
            auto output = bytes.begin();
            for (auto value : fields) {
                for (unsigned i = 0; i < 8; ++i) {
                    *output++ = static_cast<std::byte>(value & 0xffU);
                    value >>= 8U;
                }
            }
            constexpr std::string_view domain = "horo.vtx.page.settings";
            const std::array<std::span<const std::byte>, 4> fragments{std::as_bytes(std::span{domain}), bytes,
                                                                      std::as_bytes(std::span{target}), std::as_bytes(std::span{tool})};
            return ComputeSha256Fragments(fragments);
        }
    }  // namespace

    /** @copydoc PageEncoding::Resolve */
    Result<PageEncoding> PageEncoding::Resolve(const ImportRequest &request, const std::uint64_t currentSourceRevision,
                                               const TargetProfile &profile) {
        const auto layout = MeasurePages(request, currentSourceRevision, profile);
        if (layout.HasError())
            return Result<PageEncoding>::Failure(layout.ErrorValue());
        return Result<PageEncoding>::Success(FromValidated(request, profile, layout.Value().pageBytes));
    }

    /** @copydoc PageEncoding::FromValidated */
    PageEncoding PageEncoding::FromValidated(const ImportRequest &request, const TargetProfile &profile, const std::size_t bytes) {
        const auto codec = request.settings.compression == Compression::Raw ? PageCodec::Raw : PageCodec::Deflate;
        // The largest schema-1 page is 1024 x 1024 x 4, within miniz's 32-bit input domain.
        const auto maximum = codec == PageCodec::Raw ? bytes : mz_compressBound(static_cast<mz_ulong>(bytes));
        return PageEncoding{codec, bytes, static_cast<std::size_t>(maximum), EffectiveSettings(request, profile, codec)};
    }

    /** @copydoc PageEncoding::Encode */
    Result<PageReceipt> PageEncoding::Encode(const std::span<const std::byte> page, const std::span<std::byte> storage,
                                             const CancellationToken &cancellation) const {
        if (cancellation.IsCancellationRequested())
            return Result<PageReceipt>::Failure(MakeError(ExtractionCancelled));
        if (page.size() != pageBytes_ || Detail::Overlaps(page, storage))
            return Result<PageReceipt>::Failure(MakeError(ImportErrors::InvalidSource, "Expected one disjoint raw page."));
        if (storage.size() < maximumStoredBytes_)
            return Result<PageReceipt>::Failure(MakeError(ImportErrors::Capacity, "Reserve the page encoding upper bound."));
        auto length = static_cast<mz_ulong>(maximumStoredBytes_);
        if (codec_ == PageCodec::Raw) {
            std::ranges::copy(page, storage.begin());
        } else if (mz_compress2(reinterpret_cast<unsigned char *>(storage.data()), &length,
                                reinterpret_cast<const unsigned char *>(page.data()), static_cast<mz_ulong>(page.size()),
                                CompressionLevel) != MZ_OK) {
            return Result<PageReceipt>::Failure(MakeError(PageEncodingFailed));
        }
        const auto decoded = ComputeSha256(page);
        const auto stored = codec_ == PageCodec::Raw ? decoded : ComputeSha256(storage.first(length));
        if (cancellation.IsCancellationRequested())
            return Result<PageReceipt>::Failure(MakeError(ExtractionCancelled));
        return Result<PageReceipt>::Success({settingsDigest_, stored, decoded, static_cast<std::size_t>(length)});
    }

    /** @copydoc PageEncoding::Decode */
    Result<void> PageEncoding::Decode(const PageReceipt &receipt, const std::span<const std::byte> stored,
                                      const std::span<std::byte> page) const {
        if (receipt.settingsDigest != settingsDigest_)
            return Result<void>::Failure(MakeError(ImportErrors::Stale, "The page encoding recipe changed."));
        if (page.size() != pageBytes_ || Detail::Overlaps(page, stored))
            return Result<void>::Failure(MakeError(ImportErrors::InvalidSource, "Supply one disjoint page staging buffer."));
        if (stored.empty() || stored.size() != receipt.storedBytes || stored.size() > maximumStoredBytes_ ||
            ComputeSha256(stored) != receipt.storedDigest)
            return Result<void>::Failure(MakeError(PageIntegrityFailed));
        if (codec_ == PageCodec::Raw) {
            if (stored.size() != pageBytes_ || receipt.decodedDigest != receipt.storedDigest)
                return Result<void>::Failure(MakeError(PageIntegrityFailed));
            std::ranges::copy(stored, page.begin());
        } else {
            auto decoded = static_cast<mz_ulong>(page.size());
            auto consumed = static_cast<mz_ulong>(stored.size());
            if (mz_uncompress2(reinterpret_cast<unsigned char *>(page.data()), &decoded,
                               reinterpret_cast<const unsigned char *>(stored.data()), &consumed) != MZ_OK ||
                decoded != page.size() || consumed != stored.size() || ComputeSha256(page) != receipt.decodedDigest)
                return Result<void>::Failure(MakeError(PageIntegrityFailed));
        }
        return Result<void>::Success();
    }
}  // namespace Horo::VirtualTexture
