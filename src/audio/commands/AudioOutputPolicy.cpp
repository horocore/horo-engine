#include "Horo/Audio/AudioOutputPolicy.h"

namespace Horo::Audio {
    namespace {
        /** @brief Require a complete clock identity tied to the destination's callback lifetime. */
        bool BoundClock(const AudioClockExpectation &clock, const AudioDeviceEpoch &epoch) noexcept {
            return clock.owner == epoch.device.owner && clock.epoch == epoch.callbackEpoch && clock.clockGeneration &&
                   clock.discontinuityRevision && clock.producerClockDomain && clock.producerGeneration;
        }

        /** @brief Recheck the retained destination after independent device or format replacement. */
        bool ValidRoute(const AudioOutputRoute &route) noexcept {
            return MatchesAudioDeviceEpoch(route.epoch, route.epoch) && BoundClock(route.clock, route.epoch) &&
                   route.sampleRate >= MinimumAudioSampleRate && route.sampleRate <= MaximumAudioSampleRate;
        }

        /** @brief Bind negotiation, backend and clock to the same runtime and current callback generation. */
        bool ValidOutput(const AudioOutputCandidate &output) noexcept {
            const auto &clock = output.clock;
            const auto &epoch = output.epoch;
            return output.endpoint && output.probe.backend == output.discovery.backend && ValidateAudioBackendProbe(output.probe) &&
                   output.probe.availability == AudioBackendAvailability::Available &&
                   ValidateAudioDeviceNegotiation(output.request, output.discovery, output.format).status ==
                       AudioDeviceNegotiationStatus::Accepted &&
                   MatchesAudioDeviceEpoch({output.format.device, output.format.formatRevision, epoch.callbackEpoch}, epoch) &&
                   BoundClock(clock, epoch);
        }

        /** @brief Negotiation bounds channels, rate and period. At most two validated products are added. */
        AudioOutputCost Cost(const AudioOutputCandidate &output) noexcept {
            const auto channels = static_cast<std::uint64_t>(output.format.effective.layout.orderedChannels.size());
            return {channels * output.format.callbackFrames * sizeof(float), channels * output.format.effective.sampleRate};
        }

        /** @brief Publish independent destinations only after the combined limits pass. */
        AudioOutputPlan Publish(const AudioOutputPolicy &policy, const AudioOutputCandidate &game, const AudioOutputCandidate *preview,
                                const AudioOutputStatus status) noexcept {
            auto cost = Cost(game);
            if (preview) {
                const auto extra = Cost(*preview);
                cost.callbackBytes += extra.callbackBytes;
                cost.samplesPerSecond += extra.samplesPerSecond;
            }
            if (cost.callbackBytes > policy.limits.callbackBytes || cost.samplesPerSecond > policy.limits.samplesPerSecond)
                return {AudioOutputStatus::BudgetExceeded, cost, {}, {}};
            AudioOutputPlan plan{status, cost, AudioOutputRoute{game.epoch, game.clock, game.format.effective.sampleRate}, {}};
            if (preview)
                plan.preview = AudioOutputRoute{preview->epoch, preview->clock, preview->format.effective.sampleRate};
            return plan;
        }

        /** @brief Validate both actual anchors against the admitted clock and check forward progress before subtraction. */
        bool ValidWindow(const AudioOutputRoute &route, const AudioOutputClockWindow &window) noexcept {
            const auto valid = [&route](const AudioClockCorrelationSnapshot &snapshot) {
                return snapshot.clock.state == AudioSampleClockState::Running && snapshot.clock.sampleRate == route.sampleRate &&
                       MapAudioProducerTimeToSampleFrame(snapshot, route.clock, snapshot.producerNanoseconds).status ==
                           AudioClockMappingStatus::Mapped;
            };
            const auto &first = window.first.clock;
            const auto &last = window.last.clock;
            return valid(window.first) && valid(window.last) && first.observedAt.clockDomain == last.observedAt.clockDomain &&
                   first.observedAt.nanoseconds < last.observedAt.nanoseconds && first.sampleFrame < last.sampleFrame &&
                   window.first.producerNanoseconds < window.last.producerNanoseconds;
        }
    }  // namespace

    /** @copydoc AudioOutputPlan::RoutesTo */
    bool AudioOutputPlan::RoutesTo(const AudioOutputRole role, const AudioDeviceEpoch &current) const noexcept {
        if (!game || !ValidRoute(*game) || (status != AudioOutputStatus::Accepted && status != AudioOutputStatus::PreviewDisabled))
            return false;
        if (role == AudioOutputRole::Game)
            return game->epoch == current;
        return status == AudioOutputStatus::Accepted && role == AudioOutputRole::Preview && preview &&
               game->clock.owner != preview->clock.owner && ValidRoute(*preview) && preview->epoch == current;
    }

    /** @copydoc PlanAudioOutputs */
    AudioOutputPlan PlanAudioOutputs(const AudioOutputPolicy &policy, const AudioOutputCandidate &game,
                                     const AudioOutputCandidate *preview) noexcept {
        using enum AudioOutputStatus;
        if (policy.mode > AudioOutputMode::MirrorGame || policy.fallback > AudioPreviewFallback::DisableUnsupportedPreview ||
            policy.concurrent > AudioCapabilitySupport::Available)
            return {};
        if (policy.mode == AudioOutputMode::MirrorGame)
            return {UnsupportedMirror, {}, {}, {}};
        if (!ValidOutput(game))
            return {InvalidGame, {}, {}, {}};
        const bool aggregate = policy.mode == AudioOutputMode::NativeAggregate;
        if (game.nativeAggregate != aggregate ||
            (aggregate &&
             QueryAudioBackendCapability(game.probe, AudioBackendCapability::AggregateDevices) != AudioCapabilitySupport::Available))
            return {UnsupportedAggregate, {}, {}, {}};
        if (policy.mode != AudioOutputMode::GameAndPreview)
            return preview ? AudioOutputPlan{} : Publish(policy, game, nullptr, Accepted);
        if (preview) {
            if (!ValidOutput(*preview))
                return {InvalidPreview, {}, {}, {}};
            if (preview->nativeAggregate)
                return {UnsupportedAggregate, {}, {}, {}};
            if (game.endpoint == preview->endpoint || game.clock.owner == preview->clock.owner)
                return {DuplicateEndpoint, {}, {}, {}};
        }
        if (policy.concurrent != AudioCapabilitySupport::Available) {
            if (policy.fallback == AudioPreviewFallback::DisableUnsupportedPreview)
                return Publish(policy, game, nullptr, PreviewDisabled);
            return {UnsupportedConcurrent, {}, {}, {}};
        }
        return preview ? Publish(policy, game, preview, Accepted) : AudioOutputPlan{InvalidPreview, {}, {}, {}};
    }

    /** @copydoc EstimateAudioOutputDriftPpm */
    std::optional<double> EstimateAudioOutputDriftPpm(const AudioOutputPlan &plan, const AudioOutputClockWindow &game,
                                                      const AudioOutputClockWindow &preview) noexcept {
        if (!plan.game || !plan.preview || !plan.RoutesTo(AudioOutputRole::Preview, plan.preview->epoch) ||
            !ValidWindow(*plan.game, game) || !ValidWindow(*plan.preview, preview) ||
            game.first.producerClockDomain != preview.first.producerClockDomain ||
            game.first.producerGeneration != preview.first.producerGeneration ||
            game.first.producerNanoseconds != preview.first.producerNanoseconds ||
            game.last.producerNanoseconds != preview.last.producerNanoseconds)
            return std::nullopt;
        const auto seconds = [](const AudioOutputClockWindow &window) {
            return static_cast<double>(window.last.clock.sampleFrame - window.first.clock.sampleFrame) / window.first.clock.sampleRate;
        };
        const auto duration = static_cast<double>(game.last.producerNanoseconds - game.first.producerNanoseconds) / 1e9;
        return (seconds(preview) - seconds(game)) * 1e6 / duration;
    }
}  // namespace Horo::Audio
