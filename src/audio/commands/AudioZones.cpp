#include "Horo/Audio/AudioZones.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace Horo::Audio {
    namespace {
        /** @brief Control-only layer references expire before the retained batch leaves preparation. */
        struct Layer final {
            const AudioZoneRegion *region{};
            std::size_t depth{};
            double coverage{};
        };

        /** @brief One complete automation lane and its accumulated zone contribution. */
        struct Lane final {
            const AudioAutomationParameter *binding{};
            double value{};
        };

        /** @brief A send is a gain control. The graph owner supplies the exact DSP filter range. */
        bool ValidLane(const AudioParameterAddress &address, const float minimum, const float maximum) noexcept {
            if (address.kind == AudioParameterTargetKind::Send)
                return address.parameter.Value() == 1 && minimum >= 0.0F && maximum <= 16.0F;
            return address.kind == AudioParameterTargetKind::DSP;
        }

        /** @brief Use the production automation validator for ownership, range, uniqueness and continuity. */
        AudioZoneStatus Bind(const AudioZoneTransition &transition, AudioParameterAutomation &validation,
                             const std::span<Lane> lanes) noexcept {
            for (std::size_t i = 0; i < lanes.size(); ++i) {
                const auto &binding = transition.bindings[i];
                if (binding.address.bindingGeneration != transition.graphGeneration ||
                    !ValidLane(binding.address, binding.minimum, binding.maximum) || validation.Bind(binding) != AudioAutomationStatus::Ok)
                    return AudioZoneStatus::InvalidBinding;
                lanes[i] = {&binding, binding.initialValue};
            }
            std::ranges::sort(lanes, {}, [](const Lane &lane) {
                return lane.binding->address;
            });
            return validation.Seal() == AudioAutomationStatus::Ok ? AudioZoneStatus::Ok : AudioZoneStatus::InvalidTransition;
        }

        /** @brief Verify a copied observation before accessing it as a contribution. */
        AudioZoneStatus ValidateSample(const AudioZoneTransition &transition, const AudioZoneSample &sample) noexcept {
            using enum AudioZoneStatus;
            const auto &region = sample.region;
            if (!region.id.IsValid() || !region.shape.IsValid() || region.shape.owner != transition.clock.owner ||
                region.subject > AudioZoneSubject::Listener || !std::isfinite(region.blendMetres) || region.blendMetres < 0 ||
                !std::isfinite(sample.signedDistanceMetres))
                return InvalidRegion;
            if (region.targets.size() > transition.bindings.size())
                return Capacity;
            const auto &identity = region.subject == AudioZoneSubject::Listener ? transition.listener : transition.source;
            if (!identity.IsValid() || identity != sample.identity || region.shape != sample.shape || region.subject != sample.subject)
                return StaleObservation;
            if (sample.controlUpdate == 0 || sample.controlUpdate > transition.controlUpdate ||
                transition.controlUpdate - sample.controlUpdate > 1 || sample.controlUpdate != transition.zones.front().controlUpdate)
                return StaleObservation;
            return Ok;
        }

        /** @brief Compute the unclipped local contribution, with a defined hard edge at zero width. */
        double Coverage(const AudioZoneSample &sample) noexcept {
            const double distance = sample.signedDistanceMetres;
            if (distance <= 0.0)
                return 1.0;
            if (distance >= sample.region.blendMetres)
                return 0.0;
            return 1.0 - distance / sample.region.blendMetres;
        }

        /** @brief A shape can serve multiple zones, but only one generation of its runtime slot is live. */
        AudioZoneStatus CheckRegionReferences(const std::span<const AudioZoneSample> zones, const std::size_t index,
                                              std::size_t &parent) noexcept {
            using enum AudioZoneStatus;
            const auto &region = zones[index].region;
            parent = zones.size();
            for (std::size_t j = 0; j < zones.size(); ++j) {
                const auto &other = zones[j].region;
                if (j != index && region.id == other.id)
                    return InvalidRegion;
                // Earlier samples have already passed the same runtime owner check.
                if (j < index && region.shape.slot == other.shape.slot && region.shape.generation != other.shape.generation)
                    return StaleObservation;
                if (region.parent.IsValid() && region.parent == other.id && region.subject == other.subject)
                    parent = j;
            }
            return region.parent.IsValid() && parent == zones.size() ? InvalidHierarchy : Ok;
        }

        /** @brief Resolve each reference once. An index equal to the layer count denotes a root. */
        AudioZoneStatus IndexRegions(const AudioZoneTransition &transition, const std::span<Layer> layers,
                                     const std::span<std::size_t> parents) noexcept {
            using enum AudioZoneStatus;
            for (std::size_t i = 0; i < layers.size(); ++i) {
                const auto &sample = transition.zones[i];
                if (const auto status = ValidateSample(transition, sample); status != Ok)
                    return status;
                const auto &region = sample.region;
                layers[i] = {&region, 0, Coverage(sample)};
                if (const auto status = CheckRegionReferences(transition.zones, i, parents[i]); status != Ok)
                    return status;
            }
            return Ok;
        }

        /** @brief Cap coverage by every ancestor and reject cycles with a bounded nonrecursive walk. */
        AudioZoneStatus Order(const AudioZoneTransition &transition, const std::span<Layer> layers) noexcept {
            using enum AudioZoneStatus;
            std::array<std::size_t, MaximumAudioZones> parents{};
            if (const auto status = IndexRegions(transition, layers, parents); status != Ok)
                return status;
            for (std::size_t i = 0; i < layers.size(); ++i) {
                for (auto parent = parents[i]; parent != layers.size(); parent = parents[parent]) {
                    if (++layers[i].depth >= layers.size())
                        return InvalidHierarchy;
                    layers[i].coverage = std::min(layers[i].coverage, layers[parent].coverage);
                }
            }
            std::ranges::sort(layers, [](const Layer &a, const Layer &b) {
                if (a.region->priority != b.region->priority)
                    return a.region->priority < b.region->priority;
                if (a.depth != b.depth)
                    return a.depth < b.depth;
                return a.region->id > b.region->id;
            });
            return Ok;
        }

        /** @brief Interpolate in model units. Even an inactive region must have valid and unique targets. */
        bool Blend(const Layer &layer, const std::span<Lane> lanes) noexcept {
            std::array<bool, MaximumScheduledAudioCommands> seen{};
            for (const auto &target : layer.region->targets) {
                const auto lane = std::ranges::find(lanes, target.address, [](const Lane &candidate) {
                    return candidate.binding->address;
                });
                if (lane == lanes.end() || !std::isfinite(target.value) || target.value < lane->binding->minimum ||
                    target.value > lane->binding->maximum)
                    return false;
                const auto index = static_cast<std::size_t>(lane - lanes.begin());
                if (seen[index])
                    return false;
                seen[index] = true;
                lane->value = std::lerp(lane->value, static_cast<double>(target.value), layer.coverage);
            }
            return true;
        }

        /** @brief Preflight exact request IDs and durations without mutating the live render owner. */
        AudioZoneStatus PrepareRamps(const AudioZoneTransition &transition, const std::span<const Lane> lanes,
                                     AudioParameterAutomation &validation, ScheduledAudioCommandBatch &batch) noexcept {
            const auto &clock = transition.clock;
            const AudioCommandScope scope{clock.owner, clock.epoch, transition.scene};
            ScheduledAudioCommandBatch candidate{};
            candidate.target = {.kind = AudioCommandTargetKind::ExactSampleFrame,
                                .sampleFrame = clock.sampleFrame,
                                .clockGeneration = clock.generation,
                                .discontinuityRevision = clock.discontinuityRevision};
            for (const auto &lane : lanes) {
                const AudioParameterAutomationRequest request{.address = lane.binding->address,
                                                              .requestId = transition.firstRequestId + candidate.commandCount,
                                                              .clockGeneration = clock.generation,
                                                              .discontinuityRevision = clock.discontinuityRevision,
                                                              .startFrame = clock.sampleFrame,
                                                              .durationFrames = transition.durationFrames,
                                                              .targetValue = static_cast<float>(lane.value),
                                                              .curve = transition.curve};
                if (validation.Schedule(request) != AudioAutomationStatus::Ok)
                    return AudioZoneStatus::InvalidTransition;
                candidate.commands[candidate.commandCount++] = {.scope = scope, .payload = AudioAutomateParameterCommand{request}};
            }
            return NormalizeScheduledAudioCommandBatch(candidate, batch) == ScheduledAudioCommandBatchStatus::Ok
                       ? AudioZoneStatus::Ok
                       : AudioZoneStatus::InvalidTransition;
        }
    }  // namespace

    /** @copydoc AudioZoneTarget::IsValid */
    bool AudioZoneTarget::IsValid() const noexcept {
        return IsValidAudioParameterAddress(address) && std::isfinite(value) && ValidLane(address, value, value);
    }

    /** @copydoc PrepareAudioZoneTransition */
    AudioZoneStatus PrepareAudioZoneTransition(const AudioZoneTransition &transition, ScheduledAudioCommandBatch &batch,
                                               AudioZoneReport *report) noexcept {
        using enum AudioZoneStatus;
        if (transition.bindings.size() > MaximumScheduledAudioCommands || transition.zones.size() > MaximumAudioZones)
            return Capacity;
        if (transition.bindings.empty())
            return InvalidBinding;
        if (transition.controlUpdate == 0 || transition.firstRequestId == 0 ||
            std::numeric_limits<std::uint64_t>::max() - transition.firstRequestId < transition.bindings.size() - 1U)
            return InvalidTransition;

        // An exit still emits ramps even when there are no region samples to validate.
        const auto validSubject = [&](const AudioSpatialIdentity &identity) {
            return identity == AudioSpatialIdentity{} || (identity.IsValid() && identity.context == transition.scene);
        };
        if (!validSubject(transition.source) || !validSubject(transition.listener))
            return StaleObservation;

        AudioParameterAutomation validation{transition.clock, transition.scene};
        std::array<Lane, MaximumScheduledAudioCommands> storage{};
        const auto lanes = std::span(storage).first(transition.bindings.size());
        if (const auto status = Bind(transition, validation, lanes); status != Ok)
            return status;
        std::array<Layer, MaximumAudioZones> order{};
        const auto layers = std::span(order).first(transition.zones.size());
        if (const auto status = Order(transition, layers); status != Ok)
            return status;
        for (const auto &layer : layers)
            if (!Blend(layer, lanes))
                return InvalidBinding;
        const auto result = PrepareRamps(transition, lanes, validation, batch);
        if (result != Ok || !report)
            return result;
        *report = {};
        report->scene = transition.scene;
        report->controlUpdate = transition.controlUpdate;
        report->graphGeneration = transition.graphGeneration;
        report->source = transition.source;
        report->listener = transition.listener;
        for (const auto &layer : layers) {
            const auto &region = *layer.region;
            report->layers[report->layerCount++] = {region.id, region.shape, region.subject, layer.depth, layer.coverage};
        }
        for (const auto &lane : lanes)
            report->targets[report->targetCount++] = {lane.binding->address, static_cast<float>(lane.value)};
        return Ok;
    }
}  // namespace Horo::Audio
