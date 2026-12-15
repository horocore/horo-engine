#pragma once

/**
 * @file PageExtraction.h
 * @brief Deterministic extraction of uncompressed virtual texture pages on a cook worker.
 */

#include "Horo/Foundation/CancellationToken.h"
#include "Horo/VirtualTexture/SourceImport.h"

namespace Horo::VirtualTexture {
    /** @brief Exact staging requirements, excluding source bytes owned by the caller. */
    struct PageLayout final {
        std::size_t pageBytes{};    /**< One complete square page, including its border. */
        std::size_t outputBytes{};  /**< All uncompressed pages in mip, row, column order. */
        std::size_t scratchBytes{}; /**< One reusable reduced image. Zero for a single level. */
        std::uint64_t pageCount{};
        std::uint32_t mipCount{};
    };

    /** @brief A cancellation request stopped extraction before the output was accepted. */
    extern const ErrorCodeDescriptor ExtractionCancelled;

    /**
     * @brief Computes checked buffer sizes before the host reserves any storage.
     * @param request Immutable decoded source and requested settings.
     * @param currentSourceRevision Current tracked revision.
     * @param profile Selected target capabilities and limits.
     * @return Byte requirements or a typed import or capacity error.
     */
    [[nodiscard]] Result<PageLayout> MeasurePages(const ImportRequest &request, std::uint64_t currentSourceRevision,
                                                  const TargetProfile &profile);

    /**
     * @brief Revalidates the input and writes raw, bordered pages into host-owned staging buffers.
     * @param request Input pixels must remain immutable for this call.
     * @param currentSourceRevision Current tracked revision as of extraction.
     * @param profile Current immutable target configuration.
     * @param output Staging for uncompressed pages, disjoint from scratch and input.
     * @param scratch Temporary storage for mip reduction, disjoint from input and output.
     * @param cancellation Cooperative shutdown or replacement notification.
     * @return Layout of the completed prefix, or an error. Discard both buffers on cancellation.
     * @details Synchronous worker operation. No references escape and the caller alone publishes completed data.
     */
    [[nodiscard]] Result<PageLayout> ExtractPages(const ImportRequest &request, std::uint64_t currentSourceRevision,
                                                  const TargetProfile &profile, std::span<std::byte> output, std::span<std::byte> scratch,
                                                  const CancellationToken &cancellation = {});
}  // namespace Horo::VirtualTexture
