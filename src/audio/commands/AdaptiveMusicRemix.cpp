#include "Horo/Audio/AdaptiveMusicRemix.h"

#include "AdaptiveMusicPolicy.h"

#include <algorithm>
#include <array>
#include <limits>

namespace Horo::Audio {
    namespace {
        using Status = AdaptiveMusicRemixStatus;

        /** @brief Fence definition, transport, destination and closed transition windows before interpreting any layer. */
        Status CheckRequest(const AdaptiveMusicDefinition &definition, const AdaptiveMusicRemix &remix,
                            const AdaptiveMusicRemixRequest &request) noexcept {
            if (ValidateAdaptiveMusicDefinition(definition) != AdaptiveMusicStatus::Valid)
                return Status::InvalidDefinition;
            if (remix.definition != definition.id || !remix.timeline.IsValid() ||
                remix.timeline.definitionRevision != definition.revision || request.timeline != remix.timeline ||
                request.state != remix.state)
                return Status::Stale;
            if (request.sampleFrame < remix.beginFrame || (remix.transitionFrame && request.sampleFrame >= *remix.transitionFrame))
                return Status::TransitionConflict;
            if (remix.layers.empty() || remix.layers.size() > MaximumScheduledAudioCommands || !MusicPolicy::Unique(remix.layers))
                return Status::InvalidLayer;
            if (!request.firstRequestId || request.firstRequestId > std::numeric_limits<std::uint64_t>::max() - (remix.layers.size() - 1))
                return Status::InvalidRequest;
            return Status::Ready;
        }

        /** @brief Different parameter labels cannot grant independent ownership of one physical gain. */
        bool ValidLane(const AdaptiveMusicRemix &remix, const AdaptiveMusicLayer &layer) noexcept {
            using enum AudioParameterTargetKind;
            const auto &gain = layer.gain;
            if (!IsValidAudioParameterAddress(gain) || gain.owner != remix.timeline.scope.owner || (gain.kind != Voice && gain.kind != Bus))
                return false;
            for (const auto &other : remix.layers) {
                if (other.id == layer.id || other.gain.kind != gain.kind)
                    continue;
                if (gain.kind == Voice ? other.gain.voice.slot == gain.voice.slot : other.gain.bus == gain.bus)
                    return false;
            }
            return true;
        }

        /** @brief Evaluate a gated, optionally continuous axis after complete snapshot validation. */
        bool LayerGain(const AdaptiveMusicDefinition &definition, const AdaptiveMusicLayer &layer, const AdaptiveMusicStem &stem,
                       const std::span<const AdaptiveMusicValue> values, float &target) noexcept {
            if (!MusicPolicy::ValidConditions(definition, layer.conditions))
                return false;
            double scale = 1.0;
            if (layer.intensity) {
                const auto *axis = MusicPolicy::Find(definition.parameters, *layer.intensity);
                if (!axis || axis->maximum == axis->minimum)
                    return false;
                const auto *overrideValue = MusicPolicy::Find(values, axis->id);
                const double value = overrideValue ? overrideValue->value : axis->defaultValue;
                scale = (value - axis->minimum) / (static_cast<double>(axis->maximum) - axis->minimum);
            }
            target = MusicPolicy::Matches(definition, layer.conditions, values) ? static_cast<float>(stem.gain * scale) : 0.0F;
            return true;
        }

        /** @brief A positive explicit ramp must settle no later than the next committed transition. */
        Status CheckRamp(const AdaptiveMusicLayer &layer, const std::uint64_t start, const std::optional<std::uint64_t> end) noexcept {
            if (!layer.rampFrames || (layer.curve != AudioAutomationCurve::Linear && layer.curve != AudioAutomationCurve::Smoothstep) ||
                start > std::numeric_limits<std::uint64_t>::max() - layer.rampFrames)
                return Status::InvalidRamp;
            return end && start + layer.rampFrames > *end ? Status::TransitionConflict : Status::Ready;
        }
    }  // namespace

    /** @copydoc BuildAdaptiveMusicRemix */
    AdaptiveMusicRemixStatus BuildAdaptiveMusicRemix(const AdaptiveMusicDefinition &definition, const AdaptiveMusicRemix &remix,
                                                     const AdaptiveMusicRemixRequest &request,
                                                     const std::span<const AdaptiveMusicValue> values,
                                                     ScheduledAudioCommandBatch &batch) noexcept {
        if (const auto status = CheckRequest(definition, remix, request); status != Status::Ready)
            return status;
        const auto *state = MusicPolicy::Find(definition.states, remix.state);
        if (!state)
            return Status::InvalidLayer;
        const auto &stems = MusicPolicy::Find(definition.segments, state->segment)->stems;
        if (stems.size() != remix.layers.size())
            return Status::InvalidLayer;
        if (!MusicPolicy::ValidValues(definition, values))
            return Status::InvalidValues;

        std::array<const AdaptiveMusicLayer *, MaximumScheduledAudioCommands> ordered{};
        for (std::size_t index = 0; index < remix.layers.size(); ++index)
            ordered[index] = &remix.layers[index];
        auto layers = std::span{ordered}.first(remix.layers.size());
        std::ranges::sort(layers, {}, &AdaptiveMusicLayer::id);

        const auto &timeline = remix.timeline;
        ScheduledAudioCommandBatch candidate{};
        candidate.target = {AudioCommandTargetKind::ExactSampleFrame, request.sampleFrame, timeline.clockGeneration,
                            timeline.discontinuityRevision};
        std::uint32_t active{};
        for (const auto *layer : layers) {
            const auto *stem = MusicPolicy::Find(stems, layer->id);
            float gain{};
            if (!stem || !LayerGain(definition, *layer, *stem, values, gain))
                return Status::InvalidLayer;
            if (!ValidLane(remix, *layer))
                return Status::InvalidBinding;
            if (const auto status = CheckRamp(*layer, request.sampleFrame, remix.transitionFrame); status != Status::Ready)
                return status;
            if (gain > 0.0F && ++active > remix.maximumActiveLayers)
                return Status::BudgetExceeded;
            const AudioParameterAutomationRequest ramp{layer->gain,
                                                       request.firstRequestId + candidate.commandCount,
                                                       timeline.clockGeneration,
                                                       timeline.discontinuityRevision,
                                                       request.sampleFrame,
                                                       layer->rampFrames,
                                                       gain,
                                                       layer->curve};
            candidate.commands[candidate.commandCount++] = {timeline.scope, AudioAutomateParameterCommand{ramp}};
        }
        const auto normalized = NormalizeScheduledAudioCommandBatch(candidate, batch);
        return normalized == ScheduledAudioCommandBatchStatus::Ok ? Status::Ready : Status::InvalidRequest;
    }
}  // namespace Horo::Audio
