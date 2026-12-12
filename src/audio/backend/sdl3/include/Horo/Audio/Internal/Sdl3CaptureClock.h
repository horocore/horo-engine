#pragma once

/** @file Sdl3CaptureClock.h @brief SDL capture clock projection for callback-owned PCM. */
#include <cstdint>
#include <optional>

namespace Horo::Audio::Backend::Sdl3Detail {
    /** @brief Estimates block starts on the SDL monotonic clock without hardware timestamps. */
    class CaptureClock final {
    public:
        /** @brief Projects a block from the initial callback's clock origin.
         * @param firstFrame First frame of this block within the capture generation.
         * @param frames Positive frame count of this block.
         * @param rate Positive sample rate in frames per second.
         * @param arrival Host clock when this block becomes available.
         * @param requireCorrelation Whether this consumer aligns PCM with other host-clock evidence.
         * @return Start in nanoseconds, or empty on overflow or loss of host-clock correlation.
         */
        [[nodiscard]] std::optional<std::uint64_t> Timestamp(std::uint64_t firstFrame, std::uint32_t frames, std::uint32_t rate,
                                                             std::uint64_t arrival, bool requireCorrelation) noexcept;

        /** @brief Checks whether speech could still be waiting for its next callback at the requested stop.
         * @param nextFrame Frame immediately after the final published block.
         * @param maximumFrames Maximum frames in one pending callback.
         * @param rate Sample rate in frames per second.
         * @param cutoff Host clock immediately before detaching the producer.
         * @return False when even the longest admitted callback is overdue beyond the speech clock tolerance.
         */
        [[nodiscard]] bool SpeechTailCurrent(std::uint64_t nextFrame, std::uint32_t maximumFrames, std::uint32_t rate,
                                             std::uint64_t cutoff) const noexcept;

    private:
        std::optional<std::uint64_t> origin_;
    };
}  // namespace Horo::Audio::Backend::Sdl3Detail
