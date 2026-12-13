#include "Horo/Audio/AudioMusicClock.h"

#include "AudioMusicValidation.h"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>

namespace Horo::Audio {
    namespace {
        using Status = AudioMusicClockStatus;
        constexpr std::uint64_t FrameDivisor = 1'000'000ULL * AudioMusicTicksPerQuarter;

        /** @brief Exact sub-sample phase carried between tempo steps, always in FrameDivisor units. */
        struct Phase final {
            std::uint64_t frame{};
            std::uint64_t remainder{};
        };

        /** @brief Require a complete score origin and unambiguous meter through every change. */
        bool ValidTempos(const std::span<const AudioMusicTempo> tempos) noexcept {
            if (tempos.empty() || tempos.front().position != AudioMusicPosition{})
                return false;
            const AudioMusicTempo *previous{};
            for (const auto &tempo : tempos) {
                if (!tempo.microsecondsPerQuarter || tempo.microsecondsPerQuarter > 0xFF'FFFF || !tempo.beatsPerBar ||
                    !std::has_single_bit(tempo.beatUnit) || tempo.position.beat >= tempo.beatsPerBar || tempo.position.tick != 0)
                    return false;
                if (previous) {
                    const bool meterChanged = previous->beatsPerBar != tempo.beatsPerBar || previous->beatUnit != tempo.beatUnit;
                    if (tempo.position <= previous->position || (meterChanged && tempo.position.beat != 0))
                        return false;
                }
                previous = &tempo;
            }
            return true;
        }

        /** @brief Every admitted power-of-two denominator divides a whole note's 3840 ticks. */
        std::uint32_t BeatTicks(const AudioMusicTempo &tempo) noexcept {
            return 4 * AudioMusicTicksPerQuarter / tempo.beatUnit;
        }

        /** @brief Reject out-of-meter positions and off-grid beat or bar requests before conversion. */
        bool ValidPoint(const AudioMusicPoint &point, const AudioMusicTempo &tempo) noexcept {
            const auto &position = point.position;
            if (!Detail::ValidMusicTarget(point.target) || position.beat >= tempo.beatsPerBar || position.tick >= BeatTicks(tempo))
                return false;
            if (point.target.quantization == AudioMusicQuantization::Marker)
                return true;
            return position.tick == 0 && (point.target.quantization == AudioMusicQuantization::Beat || position.beat == 0);
        }

        /** @brief Advance from a tempo's exact phase. Split both factors to avoid an overflowing ticks-times-rate product. */
        bool Advance(Phase &phase, const AudioMusicTempo &tempo, const AudioMusicPosition position, const std::uint32_t rate) noexcept {
            const auto bars = static_cast<std::uint64_t>(position.bar - tempo.position.bar);
            const auto beats = bars * tempo.beatsPerBar + position.beat - tempo.position.beat;
            const auto ticks = beats * BeatTicks(tempo) + position.tick;
            const auto scale = static_cast<std::uint64_t>(tempo.microsecondsPerQuarter) * rate;
            const auto whole = ticks / FrameDivisor;
            const auto part = ticks % FrameDivisor;
            // Each residual product is bounded by the divisor squared or the 24-bit tempo times sample rate.
            const auto fraction = part * (scale % FrameDivisor) + phase.remainder;
            const auto tail = part * (scale / FrameDivisor) + fraction / FrameDivisor;
            const auto remaining = std::numeric_limits<std::uint64_t>::max() - phase.frame;
            if (tail > remaining || whole > (remaining - tail) / scale)
                return false;
            phase.frame += whole * scale + tail;
            phase.remainder = fraction % FrameDivisor;
            return true;
        }

        /** @brief Walk both ordered inputs once, including any tempo changes following the last requested point. */
        Status MapWindow(const AudioMusicTempoMap &map, const std::span<const AudioMusicPoint> points,
                         const std::span<std::uint64_t> frames) noexcept {
            Phase anchor{map.originSampleFrame};
            std::size_t next{};
            for (std::size_t index = 0; index < map.tempos.size(); ++index) {
                const auto &tempo = map.tempos[index];
                const bool last = index + 1 == map.tempos.size();
                while (next < points.size() && (last || points[next].position < map.tempos[index + 1].position)) {
                    const auto &point = points[next];
                    if (!ValidPoint(point, tempo))
                        return Status::InvalidPosition;
                    auto phase = anchor;
                    if (!Advance(phase, tempo, point.position, map.timeline.sampleRate))
                        return Status::Overflow;
                    frames[next++] = phase.frame;
                }
                if (!last && !Advance(anchor, tempo, map.tempos[index + 1].position, map.timeline.sampleRate))
                    return Status::Overflow;
            }
            return Status::Mapped;
        }
    }  // namespace

    /** @copydoc MapAudioMusicBoundaries */
    AudioMusicClockStatus MapAudioMusicBoundaries(const AudioMusicTempoMap &map, const AudioSampleClock &clock,
                                                  const std::span<const AudioMusicPoint> points,
                                                  const std::span<AudioMusicBoundary> output) noexcept {
        if (const auto status = Detail::CheckMusicClock(map.timeline, clock, 0); status != Status::Mapped)
            return status;
        if (map.tempos.size() > MaximumAudioMusicTempos || points.size() > MaximumAudioMusicBoundaries || output.size() < points.size())
            return Status::Capacity;
        if (!ValidTempos(map.tempos))
            return Status::InvalidTempoMap;
        if (!std::ranges::is_sorted(points, {}, &AudioMusicPoint::position))
            return Status::InvalidPosition;
        std::array<std::uint64_t, MaximumAudioMusicBoundaries> frames{};
        if (const auto status = MapWindow(map, points, frames); status != Status::Mapped)
            return status;
        for (std::size_t index = 0; index < points.size(); ++index)
            output[index] = {frames[index], points[index].target};
        return Status::Mapped;
    }
}  // namespace Horo::Audio
