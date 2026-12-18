#include "Horo/Editor/SequenceTimelineModel.h"

#include <algorithm>
#include <cmath>

namespace Horo::Editor {
    namespace {
        /** @brief Normalizes zoom to the timeline range. */
        double BoundedZoom(const double zoom) noexcept {
            using State = SequenceTimelineState;
            return std::isfinite(zoom) ? std::clamp(zoom, State::MinimumZoom, State::MaximumZoom) : State::MinimumZoom;
        }
    }  // namespace

    /** @copydoc SequenceTimelineState::VisibleFrames */
    std::uint64_t SequenceTimelineState::VisibleFrames(const std::uint64_t duration) const noexcept {
        if (duration == 0)
            return 1;
        const double boundedZoom = BoundedZoom(zoom);
        if (boundedZoom == MinimumZoom)
            return duration;
        return std::max<std::uint64_t>(1, static_cast<std::uint64_t>(static_cast<long double>(duration) / boundedZoom));
    }

    /** @copydoc SequenceTimelineState::Advance */
    void SequenceTimelineState::Advance(std::uint64_t duration, double frames) noexcept {
        if (!playing || !std::isfinite(frames) || frames <= 0)
            return;
        Clamp(duration);
        const auto remaining = duration ? duration - 1 - playhead : 0;
        const double elapsed = frames + subframe;
        if (!std::isfinite(elapsed) || elapsed < 0 || elapsed >= static_cast<double>(remaining)) {
            playhead += remaining;
            playing = false;
            subframe = 0;
        } else {
            const auto whole = static_cast<std::uint64_t>(elapsed);
            playhead += std::min(whole, remaining);
            subframe = elapsed - static_cast<double>(whole);
        }
        const auto span = VisibleFrames(duration);
        if (playhead < firstFrame || playhead - firstFrame >= span)
            firstFrame = playhead;
        Clamp(duration);
    }

    /** @copydoc SequenceTimelineState::Clamp */
    void SequenceTimelineState::Clamp(const std::uint64_t duration) noexcept {
        zoom = BoundedZoom(zoom);
        playhead = std::min(playhead, duration == 0 ? 0 : duration - 1);
        firstFrame = duration == 0 ? 0 : std::min(firstFrame, duration - VisibleFrames(duration));
    }

    /** @copydoc SequenceTimelineState::FrameAt */
    std::uint64_t SequenceTimelineState::FrameAt(const std::uint64_t duration, const double position) const noexcept {
        SequenceTimelineState bounded = *this;
        bounded.Clamp(duration);
        const std::uint64_t span = bounded.VisibleFrames(duration) - 1;
        if (!std::isfinite(position) || position <= 0.0)
            return bounded.firstFrame;
        if (position >= 1.0)
            return bounded.firstFrame + span;
        const long double offset = static_cast<long double>(span) * position;
        // Interior positions cannot reach the unrepresentable rounded uint64 maximum.
        const std::uint64_t frame = offset >= static_cast<long double>(span) ? span : static_cast<std::uint64_t>(offset);
        return bounded.firstFrame + frame;
    }

    /** @copydoc PickTimelineFrame */
    std::uint64_t PickTimelineFrame(const SequenceTimelineState &state, std::uint64_t duration,
                                    std::span<const Cinematic::ScalarCurveKey> keys, double position, double radius) noexcept {
        const auto frame = state.FrameAt(duration, position);
        const auto first = state.FrameAt(duration, 0);
        const auto last = state.FrameAt(duration, 1);
        if (first == last || keys.empty() || !std::isfinite(position) || !std::isfinite(radius) || radius <= 0)
            return frame;
        const auto right = std::ranges::upper_bound(keys, frame, {}, &Cinematic::ScalarCurveKey::time);
        auto picked = frame;
        auto nearest = radius;
        const auto consider = [&](const Cinematic::ScalarCurveKey &key) {
            const auto time = static_cast<std::uint64_t>(key.time);
            if (time < first || time > last)
                return;
            const auto distance = std::abs(static_cast<double>(time - first) / static_cast<double>(last - first) - position);
            if (distance <= nearest) {
                picked = time;
                nearest = distance;
            }
        };
        if (right != keys.end())
            consider(*right);
        if (right != keys.begin())
            consider(*std::prev(right));
        return picked;
    }

    /** @copydoc IsTimelineTrackAvailable */
    bool IsTimelineTrackAvailable(const Cinematic::SequenceTrackType type) noexcept {
        using enum Cinematic::SequenceTrackType;
        return type == Transform || type == Property || type == CameraCut || type == Event;
    }
}  // namespace Horo::Editor
