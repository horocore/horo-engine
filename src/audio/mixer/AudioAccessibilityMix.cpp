#include "Horo/Audio/AudioAccessibilityMix.h"

#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <array>

namespace Horo::Audio {
    namespace {
        /** @brief Require independent fader addresses and finite normalized controls. */
        bool ValidMix(const AudioAccessibilityRouting &routing, const AudioAccessibilityMix &mix) noexcept {
            const std::array buses{routing.music, routing.effects, routing.dialogue, routing.master};
            for (const auto bus : buses)
                if (!bus.IsValid() || std::ranges::count(buses, bus) != 1)
                    return false;
            const std::array gains{mix.music, mix.effects, mix.dialogue};
            return routing.mixer.IsValid() && mix.range <= AudioDynamicRange::Night && std::ranges::all_of(gains, [](const float gain) {
                return gain >= 0.0F && gain <= 1.0F;
            });
        }

        /** @brief Use the same threshold and ratio IDs as the prepared core compressor. */
        void AddCompressor(MixerSnapshotAsset &snapshot, const AudioAccessibilityRouting &routing, const AudioDynamicRange range) {
            constexpr std::array ratios{1.0F, 2.0F, 4.0F};
            const auto ratio = ratios[static_cast<std::size_t>(range)];
            const std::array values{1.0F / ratio, ratio};
            for (std::size_t i = 0; i < values.size(); ++i)
                snapshot.parameters[snapshot.parameterCount++] = {.kind = AudioParameterTargetKind::DSP,
                                                                  .bus = routing.master,
                                                                  .effect = routing.compressor,
                                                                  .parameter = AudioParameterId::Create(i + 1).Value(),
                                                                  .value = values[i]};
        }
    }  // namespace

    /** @copydoc PrepareAccessibilityMix */
    Result<PreparedAccessibilityMix> PrepareAccessibilityMix(const AudioAccessibilityRouting &routing, const AudioAccessibilityMix &mix,
                                                             const AudioProcessingFormat &format) {
        using Output = Result<PreparedAccessibilityMix>;
        if (!ValidMix(routing, mix) || !ValidateAudioProcessingFormat(format))
            return Output::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        if (mix.range != AudioDynamicRange::Full && !routing.compressor.IsValid())
            return Output::Failure(MakeError(AudioErrors::CapabilityUnavailable));
        PreparedAccessibilityMix result;
        auto &snapshot = result.snapshot;
        snapshot.mixer = routing.mixer;
        std::ranges::copy("accessibility", snapshot.name.begin());
        const auto fader = AudioParameterId::Create(1).Value();
        const float factor = mix.dialogueClarity ? 0.5F : 1.0F;
        snapshot.parameters[0] = {.bus = routing.music, .parameter = fader, .value = mix.music * factor};
        snapshot.parameters[1] = {.bus = routing.effects, .parameter = fader, .value = mix.effects * factor};
        snapshot.parameters[2] = {.bus = routing.dialogue, .parameter = fader, .value = mix.dialogue};
        snapshot.parameterCount = 3;
        if (routing.compressor.IsValid())
            AddCompressor(snapshot, routing, mix.range);
        if (mix.monoOutput) {
            auto mono = SpeakerLayoutConverter::Create(format, {format.sampleRate, MakeAudioSpeakerLayout(AudioSpeakerPreset::Mono)});
            if (mono.HasError())
                return Output::Failure(mono.ErrorValue());
            result.mono = std::move(mono).Value();
        }
        return Output::Success(std::move(result));
    }

    /** @copydoc ObserveAudioCueStart */
    std::optional<AudioCueStart> ObserveAudioCueStart(const Accessibility::CaptionCueId cue, const std::uint64_t session,
                                                      const AudioSampleClock &clock) noexcept {
        if (!session || cue.session != session || !cue.sequence || !clock.owner.IsValid() || !clock.epoch || !clock.generation ||
            !clock.discontinuityRevision || !clock.observedAt.clockDomain || clock.state != AudioSampleClockState::Running ||
            clock.sampleRate < MinimumAudioSampleRate || clock.sampleRate > MaximumAudioSampleRate)
            return std::nullopt;
        return AudioCueStart{cue, clock};
    }
}  // namespace Horo::Audio
