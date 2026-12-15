#include "Horo/Audio/EnvironmentReverb.h"

#include "Horo/Audio/AlgorithmicReverbNode.h"
#include "Horo/Audio/AudioErrors.h"
#include "Horo/Audio/CoreAudioDSPNode.h"

#include <algorithm>
#include <cmath>

namespace Horo::Audio {
    namespace {
        /** @brief Preserve the authored cutoff in the mixer's descriptor and initial parameter stream. */
        class EnvironmentFilter final : public IAudioDSPNode {
        public:
            EnvironmentFilter(const AudioProcessingFormat &format, const std::uint32_t frames, const float cutoff)
                : core_(CoreAudioDSPKind::LowPass, format, frames), descriptor_(core_.Descriptor()) {
                descriptor_.parameters.front().defaultValue = cutoff;
            }

            const AudioDSPNodeDescriptor &Descriptor() const noexcept override {
                return descriptor_;
            }

            Result<void> Prepare(const AudioDSPPrepareContext &context) override {
                return core_.Prepare(context);
            }

            AudioDSPProcessResult Process(const AudioDSPProcessContext &context) noexcept override {
                return core_.Process(context);
            }

            void Reset() noexcept override {
                core_.Reset();
            }

        private:
            CoreAudioDSPNode core_;
            AudioDSPNodeDescriptor descriptor_;
        };

        /** @brief Specialize the two admitted inserts while leaving unrelated processing to the host. */
        class EnvironmentFactory final : public IMixerDSPFactory {
        public:
            EnvironmentFactory(const AudioEffectId filter, const AudioEffectId reverb, const std::uint32_t frames, IMixerDSPFactory *other)
                : filter_(filter), reverb_(reverb), frames_(frames), other_(other) {}

            Result<MixerDSPStrategy> Create(const MixerEffectDescriptor &effect, const AudioProcessingFormat &format) override {
                if (effect.id == filter_) {
                    const auto cutoff = std::get<MixerFilterEffectParameters>(effect.parameters).cutoffHz;
                    return Result<MixerDSPStrategy>::Success(
                        {std::make_unique<EnvironmentFilter>(format, frames_, cutoff), 128ULL * format.layout.orderedChannels.size()});
                }
                if (effect.id == reverb_) {
                    auto node = std::make_unique<AlgorithmicReverbNode>(format, std::get<MixerReverbEffectParameters>(effect.parameters),
                                                                        ReverbQuality::Standard, frames_);
                    const auto work = node->MaximumOperationsPerFrame();
                    return Result<MixerDSPStrategy>::Success({std::move(node), work});
                }
                if (other_)
                    return other_->Create(effect, format);
                return Result<MixerDSPStrategy>::Failure(MakeError(AudioErrors::ProviderUnavailable));
            }

        private:
            AudioEffectId filter_, reverb_;
            std::uint32_t frames_;
            IMixerDSPFactory *other_;
        };

        /** @brief Bind normalized send gain and cutoff Hz to the exact persisted defaults and generation. */
        std::array<AudioAutomationParameter, 2> Bindings(const MixerRenderPlan &plan, const MixerRouteDescriptor &route,
                                                         const MixerEffectDescriptor &filter) {
            const auto &id = plan.Identity();
            const auto parameter = AudioParameterId::Create(1).Value();
            const auto gain = std::ranges::find(plan.Routes(), route.id, &MixerCompiledRoute::id)->gain;
            const auto cutoff = std::get<MixerFilterEffectParameters>(filter.parameters).cutoffHz;
            const AudioParameterAddress send{.kind = AudioParameterTargetKind::Send,
                                             .owner = id.owner,
                                             .voice = {},
                                             .bus = route.source,
                                             .send = route.id,
                                             .effect = {},
                                             .bindingGeneration = id.generation,
                                             .parameter = parameter};
            const AudioParameterAddress lowPass{.kind = AudioParameterTargetKind::DSP,
                                                .owner = id.owner,
                                                .voice = {},
                                                .bus = route.source,
                                                .send = {},
                                                .effect = filter.id,
                                                .bindingGeneration = id.generation,
                                                .parameter = parameter};
            constexpr std::uint32_t smoothing = 16;
            return {AudioAutomationParameter{send, 0, 1, gain, 1.0F / smoothing, smoothing},
                    AudioAutomationParameter{lowPass, 1, cutoff, cutoff, cutoff / smoothing, smoothing}};
        }

        /** @brief Reject acoustic values for a different source/listener pair, even after slot reuse. */
        bool Matches(const EnvironmentTransition &t, const AudioAcousticAppliedValue &a) noexcept {
            return a.feature == AudioAcousticFeature::EnvironmentSend && std::isfinite(a.value) && a.value >= 0 && a.value <= 1 &&
                   a.source == AudioAcousticSourceHandle{t.clock.owner, t.source.slot, t.source.generation} &&
                   a.listener == AudioAcousticListenerHandle{t.clock.owner, t.listener.slot, t.listener.generation};
        }

        /** @brief Apply an acoustic contribution only to remaining send headroom. Zero fallback is neutral. */
        float Send(const float gain, const float acoustic) noexcept {
            return std::lerp(gain, 1.0F, acoustic);
        }
    }  // namespace

    /** @copydoc CompileEnvironmentReverb */
    Result<EnvironmentReverb> CompileEnvironmentReverb(const MixerAssetSchema &asset, const MixerPlanIdentity &identity,
                                                       const MixerCompileProfile &profile, const AudioRouteId send,
                                                       IMixerDSPFactory *otherEffects) {
        using Output = Result<EnvironmentReverb>;
        if (const auto valid = ValidateMixerAssetSchema(asset, profile.schema); valid.HasError())
            return Output::Failure(valid.ErrorValue());
        const auto route = std::ranges::find(asset.routes, send, &MixerRouteDescriptor::id);
        if (route == asset.routes.end() || route->kind != MixerRouteKind::Send || !route->enabled ||
            route->tap != MixerSendTap::PostFader || route->gainDb > 0)
            return Output::Failure(MakeError(AudioErrors::GraphBuildFailed, "Expected an active post-fader environment send."));
        const auto source = std::ranges::find(asset.buses, route->source, &MixerBusDescriptor::id);
        const auto wet = std::ranges::find(asset.buses, route->destination, &MixerBusDescriptor::id);
        if (source == asset.buses.end() || source->role != MixerBusRole::Bus || source->effects.empty() || wet == asset.buses.end() ||
            wet->role != MixerBusRole::Return || wet->effects.size() != 1)
            return Output::Failure(MakeError(AudioErrors::GraphBuildFailed, "Missing environment path inserts."));
        const auto &filter = source->effects.back();
        const auto &reverb = wet->effects.front();
        if (filter.kind != MixerEffectKind::LowPass || filter.bypassed || std::get<MixerFilterEffectParameters>(filter.parameters).q != 1 ||
            reverb.kind != MixerEffectKind::Reverb || reverb.bypassed || std::get<MixerReverbEffectParameters>(reverb.parameters).mix != 1)
            return Output::Failure(MakeError(AudioErrors::GraphBuildFailed, "Expected active low pass and wet-only reverb."));
        // A second enabled path would still excite the wet return when automation reaches zero outdoors.
        if (std::ranges::any_of(asset.routes, [&route](const MixerRouteDescriptor &other) {
            return other.enabled && other.id != route->id && other.source == route->source && other.destination == route->destination;
        }))
            return Output::Failure(MakeError(AudioErrors::GraphBuildFailed, "Parallel sends bypass the environment gain."));
        EnvironmentFactory factory(filter.id, reverb.id, profile.maximumFrames, otherEffects);
        auto plan = CompileMixerGraph(asset, identity, profile, &factory);
        if (plan.HasError())
            return Output::Failure(plan.ErrorValue());
        const auto bindings = Bindings(*plan.Value(), *route, filter);
        return Output::Success({std::move(plan).Value(), bindings, identity, profile.sampleRate});
    }

    /** @copydoc EnvironmentReverb::Prepare */
    AudioZoneStatus EnvironmentReverb::Prepare(const EnvironmentTransition &t, ScheduledAudioCommandBatch &batch,
                                               AudioZoneReport *report) const noexcept {
        using enum AudioZoneStatus;
        if (t.regions.size() > MaximumAudioZones)
            return Capacity;
        if (t.clock.owner != identity.owner || t.clock.epoch != identity.epoch || t.clock.sampleRate != sampleRate || !t.source.IsValid() ||
            !t.listener.IsValid() || t.source.context != t.scene || t.listener.context != t.scene ||
            (t.acoustic && !Matches(t, *t.acoustic)))
            return StaleObservation;
        const float acoustic = t.acoustic ? t.acoustic->value : 0;
        auto lanes = bindings;
        lanes[0].initialValue = Send(bindings[0].initialValue, acoustic);
        std::array<AudioZoneSample, MaximumAudioZones> samples{};
        std::array<std::array<AudioZoneTarget, 2>, MaximumAudioZones> targets{};
        for (std::size_t i = 0; i < t.regions.size(); ++i) {
            const auto &[sample, preset] = t.regions[i];
            if (!sample.region.targets.empty() || preset > EnvironmentPreset::Underwater)
                return InvalidRegion;
            const bool underwater = preset == EnvironmentPreset::Underwater;
            const float gain = underwater ? 0.65F : preset == EnvironmentPreset::Indoor ? 0.35F : 0.0F;
            const float cutoff = lanes[1].initialValue;
            targets[i][0] = {lanes[0].address, Send(gain, acoustic)};
            targets[i][1] = {lanes[1].address, underwater ? std::min(900.0F, cutoff) : cutoff};
            samples[i] = sample;
            samples[i].region.targets = std::span(targets[i]).first(sample.subject == AudioZoneSubject::Listener ? 2 : 1);
        }
        return PrepareAudioZoneTransition({t.clock, t.scene, t.source, t.listener, identity.generation, t.controlUpdate,
                                           std::span(samples).first(t.regions.size()), lanes, t.firstRequestId, t.durationFrames, t.curve},
                                          batch, report);
    }
}  // namespace Horo::Audio
