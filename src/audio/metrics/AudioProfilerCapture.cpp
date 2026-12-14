#include "Horo/Audio/AudioProfilerCapture.h"

#include <limits>

namespace Horo::Audio {
    namespace {
        /** @brief Translate around the paired observation without a signed narrowing or wrapping either side. */
        std::optional<std::uint64_t> EngineTime(const AudioClockCorrelationSnapshot &snapshot, const std::uint64_t timestamp) noexcept {
            const auto observed = snapshot.clock.observedAt.nanoseconds;
            const auto engine = snapshot.producerNanoseconds;
            if (timestamp < observed) {
                const auto delta = observed - timestamp;
                if (delta > engine)
                    return std::nullopt;
                return engine - delta;
            }
            const auto delta = timestamp - observed;
            if (delta > std::numeric_limits<std::uint64_t>::max() - engine)
                return std::nullopt;
            return engine + delta;
        }
    }  // namespace

    /** @copydoc CaptureAudioProfilerPoint */
    std::optional<AudioProfilerPoint> CaptureAudioProfilerPoint(const AudioProfilerAnchor &anchor,
                                                                const AudioCallbackEvent &event) noexcept {
        const auto &snapshot = anchor.correlation;
        if (anchor.device.device.owner != anchor.expected.owner || snapshot.clock.state != AudioSampleClockState::Running ||
            !ValidateAudioCallbackEvent(event, anchor.device, snapshot.clock.observedAt.clockDomain))
            return std::nullopt;
        const auto engine = EngineTime(snapshot, event.timestamp.nanoseconds);
        const auto uncertainty = anchor.uncertaintyNanoseconds;
        if (!engine || uncertainty > *engine || uncertainty > std::numeric_limits<std::uint64_t>::max() - *engine)
            return std::nullopt;
        const auto earliest = *engine - uncertainty;
        const auto latest = *engine + uncertainty;
        // On a shared clock the callback already provides an independent engine timestamp.
        if (event.timestamp.clockDomain == snapshot.producerClockDomain &&
            (event.timestamp.nanoseconds < earliest || event.timestamp.nanoseconds > latest))
            return std::nullopt;
        const auto first = MapAudioProducerTimeToSampleFrame(snapshot, anchor.expected, earliest);
        const auto last = MapAudioProducerTimeToSampleFrame(snapshot, anchor.expected, latest);
        if (first.status != AudioClockMappingStatus::Mapped || last.status != AudioClockMappingStatus::Mapped)
            return std::nullopt;
        return AudioProfilerPoint{event,       anchor.expected,   {snapshot.producerClockDomain, *engine},
                                  uncertainty, first.sampleFrame, last.sampleFrame};
    }
}  // namespace Horo::Audio
