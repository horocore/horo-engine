#include "Horo/Audio/SpatialEnvironmentDebug.h"

#include <algorithm>
#include <cmath>

namespace Horo::Audio {
    namespace {
        /** @brief Require one unambiguous entry per exact pair in this page. */
        bool ValidPair(const SpatialEnvironmentDebugUpdate &update, const SpatialVoiceDebugSnapshot &entry,
                       const std::span<const SpatialEnvironmentObservation> prefix) noexcept {
            const auto &pair = entry.request;
            if (entry.sequence != update.spatialSequence || !pair.source.IsValid() || !pair.listener.IsValid() ||
                pair.source.context != update.scene || pair.listener.context != update.scene || !entry.provider.requested.IsValid() ||
                !entry.provider.selected.IsValid())
                return false;
            return std::ranges::none_of(prefix, [&](const auto &prior) {
                const auto &other = prior.spatial.request;
                return pair.source == other.source && pair.listener == other.listener;
            });
        }

        /** @brief Validate prefix bounds and exact ownership before copying layers or resolved lanes. */
        bool ValidZones(const SpatialEnvironmentDebugUpdate &update, const SpatialVoiceDebugRequest &pair,
                        const AudioZoneReport &zones) noexcept {
            if (zones.scene != update.scene || zones.graphGeneration != update.graphGeneration ||
                zones.controlUpdate != update.controlUpdate || zones.source != pair.source || zones.listener != pair.listener ||
                zones.layerCount > zones.layers.size() || !zones.targetCount || zones.targetCount > zones.targets.size())
                return false;
            for (const auto &layer : std::span(zones.layers).first(zones.layerCount))
                if (!layer.zone.IsValid() || !layer.shape.IsValid() || layer.shape.owner != update.scene.owner ||
                    layer.subject > AudioZoneSubject::Listener || !(layer.coverage >= 0 && layer.coverage <= 1))
                    return false;
            for (const auto &[address, value] : std::span(zones.targets).first(zones.targetCount))
                if (!IsValidAudioParameterAddress(address) || address.owner != update.scene.owner ||
                    address.bindingGeneration != update.graphGeneration ||
                    (address.kind != AudioParameterTargetKind::Send && address.kind != AudioParameterTargetKind::DSP) ||
                    !std::isfinite(value))
                    return false;
            return true;
        }

        /** @brief Read the exact pair through the owner, preserving neutral recovery even with no accepted ray. */
        std::optional<AudioOcclusionValue> Current(const AudioRaycastOcclusion &owner, const SpatialVoiceDebugRequest &pair) noexcept {
            const auto runtime = pair.source.context.owner;
            return owner.Current({runtime, pair.source.slot, pair.source.generation},
                                 {runtime, pair.listener.slot, pair.listener.generation});
        }
    }  // namespace

    /** @copydoc SpatialEnvironmentDebug::SpatialEnvironmentDebug */
    SpatialEnvironmentDebug::SpatialEnvironmentDebug(const AudioSceneContextHandle scene, const std::uint64_t graphGeneration,
                                                     const std::uint64_t minimumInterval) noexcept
        : scene_(scene), graphGeneration_(graphGeneration), interval_(minimumInterval) {}

    /** @copydoc SpatialEnvironmentDebug::Capture */
    SpatialEnvironmentDebugStatus SpatialEnvironmentDebug::Capture(const SpatialEnvironmentDebugUpdate &update,
                                                                   SpatialEnvironmentDebugSnapshot &output) noexcept {
        using enum SpatialEnvironmentDebugStatus;
        if (!scene_.IsValid() || !graphGeneration_ || !interval_)
            return InvalidScope;
        if (scene_ != update.scene || graphGeneration_ != update.graphGeneration || update.controlUpdate <= lastAttempt_ ||
            !update.spatialSequence || update.spatialSequence < lastSequence_)
            return Stale;
        if (lastAttempt_ && update.controlUpdate - lastAttempt_ < interval_)
            return Throttled;
        if (update.pairs.size() > MaximumSpatialEnvironmentPairs)
            return Capacity;

        lastAttempt_ = update.controlUpdate;
        SpatialEnvironmentDebugSnapshot page{scene_, graphGeneration_, update.controlUpdate, update.spatialSequence};
        for (const auto &pair : update.pairs) {
            if (!ValidPair(update, pair.spatial, std::span(page.pairs).first(page.count)))
                return InvalidPair;
            const auto &subjects = pair.spatial.request;
            auto &row = page.pairs[page.count++];
            row.spatial = pair.spatial;
            if (pair.occlusion) {
                row.occlusion = Current(*pair.occlusion, subjects);
                if (!row.occlusion || row.occlusion->controlUpdate != update.controlUpdate)
                    return InvalidOcclusion;
            }
            if (pair.zones) {
                if (!ValidZones(update, subjects, *pair.zones))
                    return InvalidZones;
                row.zones = *pair.zones;
            }
        }
        lastSequence_ = update.spatialSequence;
        output = page;
        return Ok;
    }
}  // namespace Horo::Audio
