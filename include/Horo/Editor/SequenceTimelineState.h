#pragma once

/** @file SequenceTimelineState.h @brief Transient Sequence timeline presentation state. */

#include "Horo/Cinematic/CurveSampling.h"

#include <cstdint>

namespace Horo::Editor {
    /** @brief A single request consumed by the owning document. */
    enum class SequenceEdit : std::uint8_t {
        None,
        SetCamera,
        DeleteCamera,
        ToggleCamera,
        AddProperty,
        RecordKey,
        Reload,
        SetKey,
        MoveKey,
        DeleteKey,
        Undo,
        Redo,
        Save
    };

    /** @brief Presentation state, never serialized into a Sequence asset or source history. */
    struct SequenceTimelineState final {
        static constexpr double MinimumZoom = 1.0;    /**< Fits the entire sequence. */
        static constexpr double MaximumZoom = 1024.0; /**< Maximum timeline magnification. */

        std::uint64_t firstFrame{};
        std::uint64_t playhead{};
        double zoom{MinimumZoom};
        std::uint64_t selectedTrack{};
        std::uint64_t selectedFrame{};
        std::uint64_t soloTrack{};
        std::uint64_t mutedTrack{};
        float value{};
        float incoming{};
        float outgoing{};
        Cinematic::CurveTime incomingFrames{};
        Cinematic::CurveTime outgoingFrames{};
        Cinematic::CurveInterpolation interpolation{Cinematic::CurveInterpolation::Linear};
        bool compact{}; /**< Preview the Compact cook tier's linear authoring limits. */
        bool recording{};
        bool playing{};
        bool cameraPreview{};
        std::uint64_t cameraObject{};
        bool conflict{};
        double subframe{};
        bool draggingKey{}; /**< Current frame is a preview until the pointer gesture ends. */
        bool dirty{};       /**< Projected by the workspace on every presentation. */
        SequenceEdit edit{SequenceEdit::None};

        /** @brief Advance the editor transport in source frames, retaining fractional elapsed time. */
        void Advance(std::uint64_t duration, double frames) noexcept;

        /** @brief Clamps presentation to the validated sequence range. @param duration Sequence frame count. */
        void Clamp(std::uint64_t duration) noexcept;
        /** @brief Returns the visible frame count. @param duration Sequence frame count. @return Bounded nonzero span. */
        [[nodiscard]] std::uint64_t VisibleFrames(std::uint64_t duration) const noexcept;
        /** @brief Maps a normalized canvas position to a frame. @param duration Frame count. @param position Normalized position.
         * @return Frame inside the visible interval, including its endpoints. */
        [[nodiscard]] std::uint64_t FrameAt(std::uint64_t duration, double position) const noexcept;
    };
}  // namespace Horo::Editor
