#include "Horo/Audio/AudioMiddlewareStats.h"

#include <limits>
#include <type_traits>

namespace Horo::Audio {
    namespace {
        static_assert(std::atomic<bool>::is_always_lock_free && std::atomic<std::uint64_t>::is_always_lock_free);
        static_assert(std::is_trivially_copyable_v<AudioMiddlewareStatsSnapshot>);

        /** @brief Validate only the bounded common vocabulary. No private vendor data crosses this boundary. */
        bool Valid(const AudioMiddlewareStatsSnapshot &s) noexcept {
            const auto &scope = s.scope;
            if (!scope.adapter.IsValid() || scope.model > AudioMiddlewareModel::BackendReplacement || !scope.device.device.IsValid() ||
                !scope.device.formatRevision || !scope.device.callbackEpoch || !scope.contentGeneration || !scope.adapterGeneration ||
                !s.revision || s.provenance > MiddlewareProvenance::Simulation)
                return false;
            if (s.timestamp) {
                // Incomplete identities cannot map. Leave freshness of complete identities to the control reader.
                const auto &clock = s.timestamp->expected;
                if (clock.owner != scope.device.device.owner || !clock.epoch || !clock.clockGeneration || !clock.discontinuityRevision ||
                    !clock.producerClockDomain || !clock.producerGeneration)
                    return false;
            }
            for (const auto &measurement : {s.admitted, s.active, s.physical, s.virtualVoices, s.instances, s.queueDepth, s.lagNanoseconds,
                                            s.renderLoadPpm, s.callbackLoadPpm, s.underruns, s.overruns, s.residentBankBytes, s.memoryBytes,
                                            s.streamPressurePpm, s.decodePressurePpm, s.dropped, s.faults, s.sampleFrame}) {
                if (measurement.availability > MiddlewareAvailability::Measured ||
                    (measurement.availability != MiddlewareAvailability::Measured && measurement.value))
                    return false;
            }
            return s.streamPressurePpm.value <= 1'000'000 && s.decodePressurePpm.value <= 1'000'000;
        }
    }  // namespace

    /** @copydoc AudioMiddlewareStatsBridge::AudioMiddlewareStatsBridge */
    AudioMiddlewareStatsBridge::AudioMiddlewareStatsBridge(const AudioMiddlewareStatsScope &scope) noexcept : scope_(scope) {}

    /** @copydoc AudioMiddlewareStatsBridge::Publish */
    MiddlewareStatsStatus AudioMiddlewareStatsBridge::Publish(const AudioMiddlewareStatsSnapshot &snapshot) noexcept {
        using enum MiddlewareStatsStatus;
        if (!Valid(snapshot))
            return Invalid;
        if (snapshot.scope != scope_ || snapshot.revision <= revision_)
            return Stale;
        if (ready_.load(std::memory_order_acquire)) {
            // Single writer. A saturated transport counter cannot wrap into a false clean interval.
            const auto drops = drops_.load(std::memory_order_relaxed);
            if (drops != std::numeric_limits<std::uint64_t>::max())
                drops_.store(drops + 1, std::memory_order_relaxed);
            return Full;
        }
        pending_ = snapshot;
        revision_ = snapshot.revision;
        ready_.store(true, std::memory_order_release);
        return Published;
    }

    /** @copydoc AudioMiddlewareStatsBridge::Consume */
    MiddlewareStatsStatus AudioMiddlewareStatsBridge::Consume(const AudioClockCorrelationSnapshot &correlation,
                                                              AudioMiddlewareStatsReport &report) noexcept {
        using enum MiddlewareStatsStatus;
        if (std::this_thread::get_id() != control_)
            return WrongThread;
        if (!ready_.load(std::memory_order_acquire))
            return Empty;
        report.snapshot = pending_;
        report.transportDrops = drops_.load(std::memory_order_relaxed);
        ready_.store(false, std::memory_order_release);
        report.correlation.reset();
        if (const auto &stamp = report.snapshot.timestamp)
            report.correlation = MapAudioProducerTimeToSampleFrame(correlation, stamp->expected, stamp->producerNanoseconds);
        return Consumed;
    }
}  // namespace Horo::Audio
