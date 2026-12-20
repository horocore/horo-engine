#include "Horo/Audio/AdaptiveMusicRemix.h"
#include "MixerTestFixture.h"

namespace {
    using namespace Horo::Tests::MixerFixture;

    AudioAutomationParameter Lane(const std::uint64_t bus) {
        return {{AudioParameterTargetKind::Bus, Owner, {}, IdOf<AudioBusId>(bus), {}, {}, 1, IdOf<AudioParameterId>(1)}, 0, 1, 1, 0.25F};
    }

    struct StemMixer final {
        AudioSampleClock clock{Owner, Scope.epoch, 4, 5, 0, 48'000, {}};
        AudioParameterAutomation automation{clock, Scope.scene};
        std::array<AudioAutomationParameter, 2> lanes{Lane(2), Lane(3)};
        Block melody, rhythm, output;
        std::unique_ptr<MixerRenderPlan> plan = Plan(Asset());
        std::array<MixerVoiceInput, 2> voices{Voice(*plan, melody), Voice(*plan, rhythm, 3, 2)};
        std::unique_ptr<MixerGraphRuntime> runtime = Runtime();
        AudioCommandStaging staging = Staging();
        AudioCommandRecord swap;

        StemMixer() {
            melody.left.fill(1);
            rhythm.right.fill(1);
            for (const auto &lane : lanes)
                REQUIRE(automation.Bind(lane) == AudioAutomationStatus::Ok);
            REQUIRE(automation.Seal() == AudioAutomationStatus::Ok);
            REQUIRE(plan->BindAutomation(lanes).HasValue());
            swap = Publish(*runtime, staging, plan);
        }

        template <std::size_t N> void Render(const std::array<float, N> &left, const std::array<float, N> &right) {
            const auto before = Tests::AllocationProbe::Count();
            const auto frees = Tests::AllocationProbe::FreeCount();
            const auto result =
                runtime->RenderAutomated(Scope, clock.sampleFrame ? nullptr : &swap, voices, output.View(N), {automation, clock});
            const auto allocated = Tests::AllocationProbe::Count() - before;
            const auto released = Tests::AllocationProbe::FreeCount() - frees;
            REQUIRE(result.status == MixerRenderStatus::Rendered);
            CHECK(allocated == 0);
            CHECK(released == 0);
            CHECK(std::ranges::equal(left, std::span{output.left}.first(N)));
            CHECK(std::ranges::equal(right, std::span{output.right}.first(N)));
            clock.sampleFrame += N;
            REQUIRE(automation.Advance(clock) == AudioAutomationStatus::Ok);
        }
    };

    TEST_CASE("A stale second stem leaves both audible remix ramps intact across callback boundaries", "[audio][mixer][remix]") {
        StemMixer mixer;
        const auto state = IdOf<AdaptiveMusicStateId>(1);
        const auto segment = IdOf<AdaptiveMusicSegmentId>(1);
        const auto melody = IdOf<AdaptiveMusicStemId>(1);
        const auto rhythm = IdOf<AdaptiveMusicStemId>(2);
        const auto axis = IdOf<AudioParameterId>(9);
        const auto clip = [](std::uint8_t id) {
            return AudioClipId::Create(Assets::AssetId::FromBytes({id})).Value();
        };
        const AdaptiveMusicDefinition score{AdaptiveMusicDefinitionId::Create(Assets::AssetId::FromBytes({1})).Value(),
                                            1,
                                            state,
                                            {{state, segment}},
                                            {{segment, {{melody, clip(2), 0, 64, 1}, {rhythm, clip(3), 0, 64, 1}}}},
                                            {{axis, 0, 1, 0}},
                                            {}};
        const AudioMusicTimeline timeline{{Owner, 1, 1}, score.revision, Scope, 4, 5, 48'000};
        AdaptiveMusicRemix remix{score.id,
                                 timeline,
                                 state,
                                 0,
                                 12,
                                 2,
                                 {{melody, mixer.lanes[0].address, axis, {}, 8},
                                  {rhythm, mixer.lanes[1].address, {}, {{axis, 0.5F, 1}}, 4}}};
        const auto apply = [&](const std::uint64_t id, const float intensity) {
            ScheduledAudioCommandBatch batch;
            const std::array values{AdaptiveMusicValue{axis, intensity}};
            const AdaptiveMusicRemixRequest request{timeline, state, mixer.clock.sampleFrame, id};
            REQUIRE(BuildAdaptiveMusicRemix(score, remix, request, values, batch) == AdaptiveMusicRemixStatus::Ready);
            return mixer.automation.ApplyBatch(batch);
        };

        REQUIRE(apply(1, 0) == AudioAutomationStatus::Ok);
        mixer.Render(std::array{1.0F, 0.875F}, std::array{1.0F, 0.75F});
        ++remix.layers[1].gain.bindingGeneration;
        REQUIRE(apply(3, 1) == AudioAutomationStatus::MissingParameter);
        mixer.Render(std::array{0.75F, 0.625F}, std::array{0.5F, 0.25F});

        // The rejected pair consumed neither request ID. The melody settles exactly at the transition.
        remix.layers[1].gain = mixer.lanes[1].address;
        REQUIRE(apply(3, 0.75F) == AudioAutomationStatus::Ok);
        mixer.Render(std::array{0.5F, 0.53125F, 0.5625F, 0.59375F}, std::array{0.0F, 0.25F, 0.5F, 0.75F});
        mixer.Render(std::array{0.625F, 0.65625F, 0.6875F, 0.71875F, 0.75F}, std::array{1.0F, 1.0F, 1.0F, 1.0F, 1.0F});
        ShutDown(*mixer.runtime, mixer.output);
    }
}  // namespace
