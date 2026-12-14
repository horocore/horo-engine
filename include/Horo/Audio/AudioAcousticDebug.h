#pragma once

/** @file AudioAcousticDebug.h
 * @brief Owned control-side acoustic diagnostics from admitted snapshots and completed updates.
 */

#include "Horo/Audio/AudioAcousticGeometry.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace Horo::Audio {
    inline constexpr std::size_t MaximumAudioDebugSources = 16;
    inline constexpr std::size_t MaximumAudioDebugProbes = 16;

    /** @brief Host measurements for the completed update. Missing measurements remain distinct from zero. */
    struct AudioAcousticDebugCost final {
        std::optional<std::uint64_t> workerCpuNanoseconds;
        std::optional<std::uint64_t> residentBytes;
    };

    /** @brief Previously decoded probe and exact dependency. Never read or hash artifact bytes during capture. */
    struct AudioAcousticProbeReading final {
        AudioAcousticBakeIdentity bake;
        AudioAcousticProbe probe;
        std::uint64_t sampledMilliseconds{}; /**< Same monotonic time base as the path report. */
    };

    /** @brief Immutable facts borrowed only for this control-side capture. */
    struct AudioAcousticDebugInput final {
        AudioAcousticGeometryStamp stamp; /**< Retain the publication that supplied this batch. */
        const AudioRoomSnapshot &topology;
        const AudioAcousticPathReport &paths;
        std::span<const AudioAcousticProbeReading> probes;
        AudioAcousticDebugCost cost;
    };

    /** @brief Accepted scalar and its extra arrivals or explicit degradation reason. */
    struct AudioAcousticDebugSource final {
        AudioAcousticAppliedValue direct;
        AudioAcousticStatus pathStatus{AudioAcousticStatus::InvalidResult};
        AudioAcousticPathSet arrivals;
    };

    /** @brief Numeric snapshot for one control tick. Only populated prefixes are valid. */
    struct AudioAcousticDebugSnapshot final {
        AudioAcousticGeometryStamp stamp;
        AudioRoomSnapshot topology;
        std::uint64_t controlUpdate{};
        std::uint64_t elapsedMilliseconds{};
        AudioAcousticListenerHandle listener;
        AudioAcousticPathQuality quality;
        AudioAcousticDebugCost cost;
        std::uint64_t oldestValueAgeMilliseconds{};
        std::uint64_t deadlineAgeMilliseconds{};
        std::uint64_t deadlineMisses{};
        std::uint32_t budgetDrops{};
        std::size_t fallbackCount{};
        std::size_t rejectedResults{};
        std::array<AudioAcousticDebugSource, MaximumAudioDebugSources> sources{};
        std::size_t sourceCount{};
        std::size_t omittedSources{};
        std::array<AudioAcousticProbeReading, MaximumAudioDebugProbes> probes{};
        std::size_t probeCount{};
        std::size_t omittedProbes{};
    };

    /** @brief Diagnostic capture failures never change the previous snapshot. */
    enum class AudioAcousticDebugStatus : std::uint8_t {
        Ok,
        StaleGeometry,
        InvalidReport,
        InvalidProbe
    };

    /** @brief Copy bounded evidence without executing a solver, opening an artifact or dispatching work.
     * @param geometry Current control-side authority for geometry and bake dependencies.
     * @param input Exact accepted topology, completed path report and optional host measurements.
     * @param output Owned result. Sources and probes retain input order up to the diagnostic limits.
     * @return Ok including explicit omission counts, or a stale or malformed evidence rejection.
     * @pre Call only on the serialized control owner. Pass validated probe readings from the selected artifacts.
     */
    [[nodiscard]] AudioAcousticDebugStatus CaptureAudioAcousticDebug(const AudioAcousticGeometry &geometry,
                                                                     const AudioAcousticDebugInput &input,
                                                                     AudioAcousticDebugSnapshot &output) noexcept;
}  // namespace Horo::Audio
