#include "Horo/Audio/AudioAccessibilityMix.h"
#include "MixerTestFixture.h"

using namespace Horo::Tests::MixerFixture;

namespace {
    /** @brief Pin role IDs independently of the mixer's bus labels. */
    AudioAccessibilityRouting Routing() {
        std::array<std::uint8_t, 16> identity{};
        identity[0] = 9;
        return {Assets::AssetId::FromBytes(identity),
                IdOf<AudioBusId>(2),
                IdOf<AudioBusId>(3),
                IdOf<AudioBusId>(5),
                IdOf<AudioBusId>(1),
                IdOf<AudioEffectId>(6)};
    }
}  // namespace

TEST_CASE("Accessibility controls bind independent faders and a dedicated master compressor", "[audio][mix-access]") {
    const auto routing = Routing();
    const AudioProcessingFormat format{48'000, Profile().outputLayout};
    const AudioAccessibilityMix mix{0.8F, 0.6F, 0.0F, AudioDynamicRange::Night, true, true};
    const auto result = PrepareAccessibilityMix(routing, mix, format);
    REQUIRE(result.HasValue());
    const auto &prepared = result.Value();
    const auto &snapshot = prepared.snapshot;
    REQUIRE(ValidateMixerSnapshot(snapshot) == MixerSnapshotStatus::Ok);
    REQUIRE(snapshot.parameterCount == 5);
    const std::array expected{0.4F, 0.3F, 0.0F, 0.25F, 4.0F};
    const std::array buses{routing.music, routing.effects, routing.dialogue, routing.master, routing.master};
    std::array<AudioAutomationParameter, 5> bindings{};
    for (std::size_t i = 0; i < bindings.size(); ++i) {
        const auto &parameter = snapshot.parameters[i];
        CHECK(parameter.bus == buses[i]);
        CHECK(parameter.value == expected[i]);
        bindings[i] = {.address = {.kind = i < 3 ? AudioParameterTargetKind::Bus : AudioParameterTargetKind::DSP,
                                   .owner = Owner,
                                   .bus = buses[i],
                                   .effect = i < 3 ? AudioEffectId{} : routing.compressor,
                                   .bindingGeneration = 2,
                                   .parameter = IdOf<AudioParameterId>(i == 4 ? 2 : 1)},
                       .minimum = 0,
                       .maximum = i == 4 ? 20.0F : 1.0F,
                       .initialValue = 1.0F};
    }
    const MixerSnapshotTransitionRequest transition{Scope, {AudioCommandTargetKind::ExactSampleFrame, 128, 1, 1}, 1, 1};
    PreparedMixerSnapshot resolved;
    REQUIRE(PrepareMixerSnapshot(snapshot, routing.mixer, bindings, transition, resolved) == MixerSnapshotStatus::Ok);
    CHECK(resolved.batch.commandCount == 5);
    bindings[4].address.effect = IdOf<AudioEffectId>(7);
    CHECK(PrepareMixerSnapshot(snapshot, routing.mixer, bindings, transition, resolved) != MixerSnapshotStatus::Ok);

    REQUIRE(prepared.mono);
    Block input, output;
    input.left[0] = 0.5F;
    input.right[0] = -0.25F;
    output.layout = MakeAudioSpeakerLayout(AudioSpeakerPreset::Mono);
    auto mono = output.View();
    mono.planes = mono.planes.first(1);
    REQUIRE(prepared.mono->Process(input.View(), mono).accepted);
    CHECK(output.left[0] == 0.125F);
}

TEST_CASE("Accessibility mix rejects unsupported compression, shared faders and malformed gains", "[audio][mix-access]") {
    auto routing = Routing();
    const AudioProcessingFormat format{48'000, Profile().outputLayout};
    routing.compressor = {};
    const auto defaults = PrepareAccessibilityMix(routing, {}, format);
    REQUIRE(defaults.HasValue());
    CHECK(defaults.Value().snapshot.parameterCount == 3);
    CHECK_FALSE(defaults.Value().mono);
    CHECK(PrepareAccessibilityMix(routing, {.range = AudioDynamicRange::Reduced}, format).HasError());
    CHECK(PrepareAccessibilityMix(routing, {.music = std::numeric_limits<float>::quiet_NaN()}, format).HasError());
    routing.dialogue = routing.effects;
    CHECK(PrepareAccessibilityMix(routing, {}, format).HasError());
}

TEST_CASE("Important cue timing preserves semantic identity across independent audio delivery", "[audio][mix-access]") {
    const Accessibility::CaptionCueId id{7, 9};
    AudioSampleClock clock{Owner, 3, 4, 5, 600, 48'000, {1, 0}};
    const auto observed = ObserveAudioCueStart(id, id.session, clock);
    REQUIRE(observed);
    CHECK(observed->cue == id);
    CHECK(observed->clock.sampleFrame == 600);
    CHECK_FALSE(ObserveAudioCueStart(id, 8, clock));
    clock.state = AudioSampleClockState::Paused;
    CHECK_FALSE(ObserveAudioCueStart(id, id.session, clock));
}
