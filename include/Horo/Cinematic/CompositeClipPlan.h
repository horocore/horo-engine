#pragma once

/** @file CompositeClipPlan.h @brief Bounded random-access evaluation of nested media occurrences. */

#include "Horo/Cinematic/SequenceAsset.h"

#include <optional>

namespace Horo::Cinematic {
    /** @brief Stable per-occurrence slot. Inactive slots explicitly clear the previous sample. */
    struct CompositeClipSlot final {
        std::optional<std::size_t> parent;
        std::optional<SequenceClipSample> sample;
        bool operator==(const CompositeClipSlot &) const = default;
    };

    /** @brief Owns a depth-first expansion of the admitted clip graph, independent of source lifetime. */
    class CompositeClipPlan final {
    public:
        /** @brief Check the graph and bound repeated child instances before publication.
         * @param root Source sequence. @param tier Active cook limits. @param children Resolved sequences.
         * @param media Resolved media snapshot. @return Immutable plan or typed admission error. */
        [[nodiscard]] static Result<CompositeClipPlan> Create(const SequenceAsset &root, SequenceCookTier tier,
                                                              std::span<const SequenceAsset> children,
                                                              std::span<const SequenceResolvedReference> media);

        /** @brief Required output slots, including inactive lanes and nested occurrences. */
        [[nodiscard]] std::size_t Size() const noexcept {
            return lanes_.size();
        }

        /** @brief Evaluate parents before descendants without allocating or retaining playback state.
         * @param frame Root frame. @param output Caller-owned storage with at least Size() elements.
         * @return Success or a frame/capacity error before any output is modified. */
        [[nodiscard]] Result<void> Sample(std::uint64_t frame, std::span<CompositeClipSlot> output) const;

    private:
        struct Lane {
            std::optional<std::size_t> parent;
            TrackId track;
            SequenceAssetReference reference;
            std::vector<SubSequenceWindow> windows;
        };

        explicit CompositeClipPlan(std::uint64_t duration) : duration_(duration) {}

        Result<void> Expand(const SequenceAsset &source, std::span<const SequenceAsset> children, const SequenceCookLimits &limits,
                            std::optional<std::size_t> parent);
        std::uint64_t duration_;
        std::size_t windowCount_{};
        std::vector<Lane> lanes_;
    };
}  // namespace Horo::Cinematic
