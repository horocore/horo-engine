#include "Horo/Audio/AudioAcousticDebug.h"

#include <algorithm>
#include <cmath>

namespace Horo::Audio {
    namespace {
        /** @brief Check bounds and identity before indexing either report prefix. */
        [[nodiscard]] bool ValidReport(const AudioAcousticDebugInput &input) noexcept {
            const auto &report = input.paths;
            return report.controlUpdate != 0 && report.listener.IsValid() && report.listener.owner == input.stamp.scene.owner &&
                   report.resultCount <= report.results.size() && report.control.fallbackCount <= report.control.fallbacks.size() &&
                   report.control.oldestValueAgeMilliseconds <= report.elapsedMilliseconds &&
                   report.control.deadlineAgeMilliseconds <= report.elapsedMilliseconds && report.quality.IsValid();
        }

        /** @brief Publish only accepted occlusion values and the matching provider's admitted path prefix. */
        [[nodiscard]] bool CopySources(const AudioAcousticPathReport &report, AudioAcousticDebugSnapshot &snapshot) noexcept {
            for (std::size_t index = 0; index < report.resultCount; ++index) {
                const auto &direct = report.control.results[index];
                if (direct.status != AudioAcousticStatus::Ok) {
                    ++snapshot.rejectedResults;
                    continue;
                }
                const auto &path = report.results[index];
                const auto &value = direct.applied;
                if (path.provider != snapshot.stamp.provider || path.providerGeneration != snapshot.stamp.providerGeneration ||
                    !value.source.IsValid() || value.source.owner != report.listener.owner || value.listener != report.listener ||
                    value.feature != AudioAcousticFeature::Occlusion || !std::isfinite(value.value) || value.value < 0 || value.value > 1)
                    return false;
                if (snapshot.sourceCount == snapshot.sources.size()) {
                    ++snapshot.omittedSources;
                    continue;
                }
                if (path.status == AudioAcousticStatus::Ok) {
                    if (report.quality.Classify(path.arrivals) != AudioAcousticStatus::Ok)
                        return false;
                } else if (path.arrivals.count != 0) {
                    return false;
                }
                snapshot.sources[snapshot.sourceCount++] = {value, path.status, path.arrivals};
            }
            return true;
        }

        /** @brief Inspect only the bounded visible prefix of host-decoded probes. */
        [[nodiscard]] bool CopyProbes(const AudioAcousticGeometry &geometry, std::span<const AudioAcousticProbeReading> probes,
                                      AudioAcousticDebugSnapshot &snapshot) noexcept {
            const auto rooms = std::span(snapshot.topology.rooms).first(snapshot.topology.roomCount);
            snapshot.probeCount = std::min(probes.size(), snapshot.probes.size());
            snapshot.omittedProbes = probes.size() - snapshot.probeCount;
            for (std::size_t index = 0; index < snapshot.probeCount; ++index) {
                const auto &reading = probes[index];
                if (reading.sampledMilliseconds > snapshot.elapsedMilliseconds ||
                    std::ranges::find(rooms, reading.probe.room, &AudioRoom::id) == rooms.end() ||
                    !geometry.Matches(snapshot.stamp, reading.probe.region, reading.bake))
                    return false;
                snapshot.probes[index] = reading;
            }
            return true;
        }
    }  // namespace

    /** @copydoc CaptureAudioAcousticDebug */
    AudioAcousticDebugStatus CaptureAudioAcousticDebug(const AudioAcousticGeometry &geometry, const AudioAcousticDebugInput &input,
                                                       AudioAcousticDebugSnapshot &output) noexcept {
        using enum AudioAcousticDebugStatus;
        const auto &rooms = input.topology;
        if (!geometry.IsCurrent(input.stamp) || rooms.scene != input.stamp.scene || rooms.revision != input.stamp.topologyRevision)
            return StaleGeometry;
        if (rooms.roomCount > rooms.rooms.size() || rooms.portalCount > rooms.portals.size() || !ValidReport(input))
            return InvalidReport;
        const auto &paths = input.paths;
        AudioAcousticDebugSnapshot snapshot;
        snapshot.stamp = input.stamp;
        snapshot.topology = rooms;
        snapshot.controlUpdate = paths.controlUpdate;
        snapshot.elapsedMilliseconds = paths.elapsedMilliseconds;
        snapshot.listener = paths.listener;
        snapshot.quality = paths.quality;
        snapshot.cost = input.cost;
        snapshot.oldestValueAgeMilliseconds = paths.control.oldestValueAgeMilliseconds;
        snapshot.deadlineAgeMilliseconds = paths.control.deadlineAgeMilliseconds;
        snapshot.deadlineMisses = paths.control.deadlineMisses;
        snapshot.budgetDrops = paths.control.budgetDrops;
        snapshot.fallbackCount = paths.control.fallbackCount;
        if (!CopySources(paths, snapshot))
            return InvalidReport;
        if (!CopyProbes(geometry, input.probes, snapshot))
            return InvalidProbe;
        output = snapshot;
        return Ok;
    }
}  // namespace Horo::Audio
