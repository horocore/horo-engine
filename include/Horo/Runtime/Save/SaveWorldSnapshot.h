#pragma once

/**
 * @file SaveWorldSnapshot.h
 * @brief Owner-thread publication of paged canonical records for detached encoding.
 */

#include "Horo/Runtime/Save/SaveCaptureSnapshot.h"

namespace Horo::Runtime {
    /** @brief Source cut prepared by a world owner before entering the capture barrier. */
    struct SaveWorldGeneration final {
        CanonicalCaptureEpoch epoch;      /**< Logical simulation tick. */
        std::uint64_t sceneIncarnation{}; /**< Scene lifetime, fixed until this owner is destroyed. */
        std::uint64_t sceneRevision{};    /**< Committed revision at this tick. */
        [[nodiscard]] constexpr auto operator<=>(const SaveWorldGeneration &) const noexcept = default;
    };

    /** @brief Borrowed replacement bytes for one stable canonical page index. */
    struct SaveWorldPage final {
        std::size_t index{};              /**< Zero-based position in the canonical byte stream. */
        std::span<const std::byte> bytes; /**< Copied during publication, empty for an evicted page. */
    };

    /** @brief Per-owner ceilings for live, staging and worker-held canonical bytes. */
    struct SaveWorldSnapshotLimits final {
        std::size_t pageCount{};              /**< Fixed page table length including empty pages. */
        std::uint64_t generationBytes{};      /**< Maximum aggregate payload in one generation. */
        std::uint64_t residentPayloadBytes{}; /**< Includes two generations of publication headroom. */
        std::size_t pinnedGenerations{};      /**< Distinct worker generations, at most 64. */
    };

    /** @brief Single-owner copy-on-write record. Only immutable pins may cross threads.
     *
     * Publish at a simulation boundary after mutation jobs join. Pin at the matching
     * capture barrier and pass the result to ICanonicalCaptureSink::WriteImmutable.
     * Destroy the owner on shutdown. Existing pins remain readable until the final
     * worker releases them, including on cancellation and error paths.
     */
    class SaveWorldSnapshot final {
    public:
        SaveWorldSnapshot(const SaveWorldSnapshot &) = delete;
        SaveWorldSnapshot &operator=(const SaveWorldSnapshot &) = delete;
        SaveWorldSnapshot(SaveWorldSnapshot &&) noexcept = default;
        SaveWorldSnapshot &operator=(SaveWorldSnapshot &&) noexcept = default;

        /** @brief Reserves a bounded generation ledger before safe-point work.
         * @param limits Explicit per-record payload and page budgets.
         * @return Empty owner or a typed budget/allocation failure.
         */
        [[nodiscard]] static Result<SaveWorldSnapshot> Create(SaveWorldSnapshotLimits limits);

        /** @brief Atomically advances one record, sharing unchanged immutable pages.
         * @param generation Strictly newer tick in the same scene, with nondecreasing revision.
         * @param changes Strictly ascending replacements. The first publication supplies all pages.
         * @return Success or a typed failure leaving the last complete generation untouched.
         */
        [[nodiscard]] Result<void> Publish(SaveWorldGeneration generation, std::span<const SaveWorldPage> changes);

        /** @brief Pins the exact prepared root without copying pages or retaining a live owner.
         * @param source Provenance from the capture context.
         * @return Immutable record or a stale, allocation or backpressure error.
         */
        [[nodiscard]] Result<std::shared_ptr<const IImmutableCanonicalPayload>> Pin(const RuntimeSaveCaptureProvenance &source);

    private:
        struct Root;
        explicit SaveWorldSnapshot(SaveWorldSnapshotLimits limits);
        SaveWorldSnapshotLimits limits_;
        std::shared_ptr<const Root> current_;
        std::vector<std::weak_ptr<const IImmutableCanonicalPayload>> pins_;
        std::weak_ptr<const IImmutableCanonicalPayload> currentPin_;
    };
}  // namespace Horo::Runtime
