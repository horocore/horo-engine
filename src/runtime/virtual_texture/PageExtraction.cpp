#include "Horo/VirtualTexture/PageExtraction.h"

#include "MipFilter.h"

#include <algorithm>
#include <functional>
#include <limits>

namespace Horo::VirtualTexture {
    const ErrorCodeDescriptor ExtractionCancelled{.domain = ErrorDomainId{"horo.vtx.cook"},
                                                  .code = ErrorCode{"vtx.cook.cancelled"},
                                                  .defaultSeverity = ErrorSeverity::Info,
                                                  .summary = "Virtual texture extraction cancelled.",
                                                  .remediationHint = "Discard staging bytes and retry with a current source.",
                                                  .retryable = true,
                                                  .deprecatedBy = std::nullopt};

    namespace {
        /** @brief Avoids relational comparisons between pointers to unrelated allocations. */
        bool Overlaps(std::span<const std::byte> left, std::span<const std::byte> right) noexcept {
            const std::less<const std::byte *> before;
            return !left.empty() && !right.empty() && before(left.data(), right.data() + right.size()) &&
                   before(right.data(), left.data() + left.size());
        }

        /** @brief Maps borders and the unused interior of a partial page to the same image domain. */
        std::size_t Address(const std::int64_t coordinate, const std::int64_t size, const AddressMode mode) noexcept {
            if (mode == AddressMode::Clamp)
                return static_cast<std::size_t>(std::clamp<std::int64_t>(coordinate, 0, size - 1));
            const auto wrapped = coordinate % size;
            return static_cast<std::size_t>(wrapped < 0 ? wrapped + size : wrapped);
        }

        /** @brief Streams one level into the preflighted page inventory without auxiliary page copies. */
        bool WriteLevel(const Detail::Level level, const ImportSettings &settings, std::span<std::byte> &remaining,
                        const CancellationToken &cancellation) noexcept {
            const auto edge = settings.pageSize + 2 * settings.border;
            for (std::int64_t top = 0; top < level.height; top += settings.pageSize) {
                for (std::int64_t left = 0; left < level.width; left += settings.pageSize) {
                    for (std::uint32_t y = 0; y < edge; ++y) {
                        if (cancellation.IsCancellationRequested())
                            return false;
                        const auto row = Address(top + y - settings.border, level.height, settings.address) * level.width;
                        for (std::uint32_t x = 0; x < edge; ++x) {
                            const auto column = Address(left + x - settings.border, level.width, settings.address);
                            const auto offset = (row + column) * level.channels;
                            std::copy_n(level.bytes.data() + offset, level.channels, remaining.data());
                            remaining = remaining.subspan(level.channels);
                        }
                    }
                }
            }
            return true;
        }
    }  // namespace

    /** @copydoc MeasurePages */
    Result<PageLayout> MeasurePages(const ImportRequest &request, const std::uint64_t currentSourceRevision,
                                    const TargetProfile &profile) {
        const auto plan = ValidateImport(request, currentSourceRevision, profile);
        if (plan.HasError())
            return Result<PageLayout>::Failure(plan.ErrorValue());
        const auto &image = plan.Value();
        const std::size_t channels = image.format == PixelFormat::R8 ? 1 : 4;
        const auto edge = image.settings.pageSize + 2 * image.settings.border;
        const auto pageBytes = channels * edge * edge;
        if (image.pageCount > std::numeric_limits<std::size_t>::max() / pageBytes)
            return Result<PageLayout>::Failure(MakeError(ImportErrors::Capacity, "Page output exceeds the address space."));
        const auto scratchBytes = image.mipCount == 1 ? 0 : channels * std::max(1U, image.width / 2) * std::max(1U, image.height / 2);
        return Result<PageLayout>::Success({pageBytes, pageBytes * static_cast<std::size_t>(image.pageCount), scratchBytes,
                                            image.pageCount, image.mipCount});
    }

    /** @copydoc ExtractPages */
    Result<PageLayout> ExtractPages(const ImportRequest &request, const std::uint64_t currentSourceRevision, const TargetProfile &profile,
                                    std::span<std::byte> output, const std::span<std::byte> scratch,
                                    const CancellationToken &cancellation) {
        const auto cancelled = [] { return Result<PageLayout>::Failure(MakeError(ExtractionCancelled)); };
        if (cancellation.IsCancellationRequested())
            return cancelled();
        auto measured = MeasurePages(request, currentSourceRevision, profile);
        if (measured.HasError())
            return measured;
        const auto &layout = measured.Value();
        if (output.size() < layout.outputBytes || scratch.size() < layout.scratchBytes)
            return Result<PageLayout>::Failure(MakeError(ImportErrors::Capacity, "Reserve the measured page and mip storage."));
        if (Overlaps(output, request.pixels) || Overlaps(scratch, request.pixels) || Overlaps(output, scratch))
            return Result<PageLayout>::Failure(MakeError(ImportErrors::InvalidSource, "Source, output and scratch must be disjoint."));

        Detail::Level level{request.pixels, request.width, request.height, request.format == PixelFormat::R8 ? 1U : 4U};
        for (std::uint32_t mip = 0; mip < layout.mipCount; ++mip) {
            if (mip > 0) {
                if (!Detail::Reduce(level, request.settings.semantic, scratch, cancellation))
                    return cancelled();
                level = level.Next(scratch);
            }
            if (!WriteLevel(level, request.settings, output, cancellation))
                return cancelled();
        }
        if (cancellation.IsCancellationRequested())
            return cancelled();
        return measured;
    }
}  // namespace Horo::VirtualTexture
