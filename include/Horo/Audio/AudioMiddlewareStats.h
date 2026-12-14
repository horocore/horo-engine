#pragma once

/** @file AudioMiddlewareStats.h
 * @brief Numeric, generation-scoped adapter telemetry transferred without invoking external code.
 */

#include "Horo/Audio/AudioClock.h"
#include "Horo/Audio/AudioMiddlewareModel.h"

#include <atomic>
#include <optional>
#include <thread>

namespace Horo::Audio {
    /** @brief Absence is explicit. Only Measured carries a value, including measured zero. */
    enum class MiddlewareAvailability : std::uint8_t {
        Unknown,
        Unsupported,
        Measured
    };

    /** @brief Normalized nonnegative measurement with units fixed by the schema. */
    struct MiddlewareMeasurement final {
        MiddlewareAvailability availability{};
        std::uint64_t value{};
    };

    /** @brief Origin of one complete observation. No vendor labels or raw handles are admitted. */
    enum class MiddlewareProvenance : std::uint8_t {
        Adapter,
        Host,
        Simulation
    };

    /** @brief Fixed publication identity. Construct a new channel on any generation change. */
    struct AudioMiddlewareStatsScope final {
        AudioContributionId adapter;
        AudioMiddlewareModel model{};
        AudioDeviceEpoch device;
        std::uint64_t contentGeneration{};
        std::uint64_t adapterGeneration{};
        bool operator==(const AudioMiddlewareStatsScope &) const noexcept = default;
    };

    /** @brief Optional producer timestamp carrying the exact source and sample-clock correlation identity. */
    struct MiddlewareTimestamp final {
        AudioClockExpectation expected;
        std::uint64_t producerNanoseconds{};
    };

    /** @brief One adapter-owned numeric snapshot. Counters are cumulative within this scope.
     * CPU loads use parts per million of the deadline and may exceed unity. Queue lag uses nanoseconds.
     * Stream and decoder pressure are fractions in [0, 1000000]. Sample cursor is independent of mapped time.
     */
    struct AudioMiddlewareStatsSnapshot final {
        AudioMiddlewareStatsScope scope;
        MiddlewareProvenance provenance{};
        std::uint64_t revision{};
        MiddlewareMeasurement admitted, active, physical, virtualVoices, instances;
        MiddlewareMeasurement queueDepth, lagNanoseconds, renderLoadPpm, callbackLoadPpm;
        MiddlewareMeasurement underruns, overruns, residentBankBytes, memoryBytes;
        MiddlewareMeasurement streamPressurePpm, decodePressurePpm, dropped, faults, sampleFrame;
        std::optional<MiddlewareTimestamp> timestamp;
    };

    /** @brief Control-side projection. Only a Mapped correlation contains a usable projected frame. */
    struct AudioMiddlewareStatsReport final {
        AudioMiddlewareStatsSnapshot snapshot;
        std::optional<AudioClockMappingResult> correlation;
        std::uint64_t transportDrops{};
    };

    /** @brief Rejections never overwrite pending observations or advance the accepted revision. */
    enum class MiddlewareStatsStatus : std::uint8_t {
        Published,
        Full,
        Stale,
        Invalid,
        Empty,
        WrongThread,
        Consumed
    };

    /** @brief Single bounded handoff per generation. One designated producer and the creating control consumer.
     * Quiesce both participants before destruction. Only best-effort telemetry may use this channel.
     */
    class AudioMiddlewareStatsBridge final {
    public:
        /** @brief Bind immutable identity on control. @param scope Exact adapter and output generations. */
        explicit AudioMiddlewareStatsBridge(const AudioMiddlewareStatsScope &scope) noexcept;
        /** @brief Nonblocking fixed copy from a single producer. No SDK call or clock read.
         * @param snapshot Complete normalized observation. @return Publication disposition.
         */
        [[nodiscard]] MiddlewareStatsStatus Publish(const AudioMiddlewareStatsSnapshot &snapshot) noexcept;
        /** @brief Consume only on control. Invalid clock evidence leaves the measured cursor intact.
         * @param correlation Current paired clock snapshot.
         * @param report Replaced only on successful consumption. @return Consumption disposition.
         */
        [[nodiscard]] MiddlewareStatsStatus Consume(const AudioClockCorrelationSnapshot &correlation,
                                                    AudioMiddlewareStatsReport &report) noexcept;

    private:
        const AudioMiddlewareStatsScope scope_;
        const std::thread::id control_{std::this_thread::get_id()};
        AudioMiddlewareStatsSnapshot pending_;
        std::uint64_t revision_{};
        std::atomic<bool> ready_{};
        std::atomic<std::uint64_t> drops_{};
    };
}  // namespace Horo::Audio
