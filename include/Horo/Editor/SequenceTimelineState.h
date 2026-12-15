#pragma once

/** @file SequenceTimelineState.h @brief Transient Sequence timeline presentation state. */

#include <cstdint>

namespace Horo::Editor {
    /** @brief Presentation state, never serialized into a Sequence asset or source history. */
    struct SequenceTimelineState final {
        static constexpr double MinimumZoom = 1.0;    /**< Fits the entire sequence. */
        static constexpr double MaximumZoom = 1024.0; /**< Maximum timeline magnification. */

        std::uint64_t firstFrame{};
        std::uint64_t playhead{};
        double zoom{MinimumZoom};

        /** @brief Clamps presentation to the validated sequence range. @param duration Sequence frame count. */
        void Clamp(std::uint64_t duration) noexcept;
        /** @brief Returns the visible frame count. @param duration Sequence frame count. @return Bounded nonzero span. */
        [[nodiscard]] std::uint64_t VisibleFrames(std::uint64_t duration) const noexcept;
        /** @brief Maps a normalized canvas position to a frame. @param duration Frame count. @param position Normalized position.
         * @return Frame inside the visible interval, including its endpoints. */
        [[nodiscard]] std::uint64_t FrameAt(std::uint64_t duration, double position) const noexcept;
    };
}  // namespace Horo::Editor
