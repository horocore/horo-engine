#include "AudioFrontendTestFixture.h"
#include "Horo/Cinematic/SequenceMedia.h"
#include "NestedMediaTestSupport.h"

#include <algorithm>
#include <catch2/catch_approx.hpp>
#include <cmath>

namespace Horo::Tests::VoiceRenderFixture {
    namespace {
        using Intent = AudioCinematicIntent;
        using Disposition = AudioFrontendOperationDisposition;
        constexpr AudioCinematicLane dialogue{1, 2, 3, 4, 5, AudioCinematicKind::Dialogue};

        AudioClockExpectation Expected(const std::uint64_t generation = 1) {
            return {Owner, Scope.epoch, 1, 1, 7, generation};
        }

        AudioClockCorrelationSnapshot Clock(const std::uint64_t generation, const std::uint64_t frame) {
            return {{Owner, Scope.epoch, 1, 1, frame, 48000, {1, 1000}}, 7, generation, 0, 0, 100'000'000};
        }

        void QuietIntro(std::span<float> pcm) {
            std::fill_n(pcm.begin(), 48, 0.125F);
        }

        struct Cinema {
            PreviewRig rig;

            explicit Cinema(const AudioCinematicClip *clip = nullptr, PreviewRig::ResidentSource source = {})
                : rig(16, AudioLatencyProfile::Balanced, 1, AudioBackendKind::NullAudio, std::nullopt, clip, source) {
                REQUIRE(rig.frontend->BindCinematic(dialogue, Expected()).HasValue());
                rig.Activate();
            }

            auto Submit(const AudioCinematicRequest &request) {
                return rig.frontend->ScheduleCinematic(request, Clock(request.generation, rig.output->null->SampleFrame()));
            }

            std::uint64_t Stage(const AudioCinematicRequest &request) {
                const auto admitted = Submit(request);
                REQUIRE(admitted.HasValue());
                REQUIRE(admitted.Value().status == AudioCommandStagingStatus::Ok);
                REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
                return admitted.Value().sequence;
            }

            void Render() {
                REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
                const auto before = AllocationProbe::Count();
                const auto frees = AllocationProbe::FreeCount();
                const auto result = rig.output->null->AdvanceCallback();
                const auto after = AllocationProbe::Count();
                const auto freed = AllocationProbe::FreeCount();
                REQUIRE(result.HasValue());
                REQUIRE(after == before);
                REQUIRE(freed == frees);
            }

            void Expect(const std::uint64_t sequence, const Disposition disposition = Disposition::Applied) {
                std::array<AudioFrontendOperationResult, 1> result;
                REQUIRE(rig.frontend->DrainTransportResults(result) == 1);
                CHECK(result.front().acceptedSequence == sequence);
                CHECK(result.front().disposition == disposition);
            }

            void Run(const AudioCinematicRequest &request) {
                const auto id = Stage(request);
                Render();
                Expect(id);
            }
        };

        TEST_CASE("Cinematic clip preroll wraps the authored loop without advancing the device clock", "[audio][frontend][cinematic]") {
            AudioCinematicClip clip{dialogue, 7, 100, 2'000'000, 0.5F, 1.0F, true};
            Cinema c(&clip, {QuietIntro});
            c.Run({dialogue, 7, 2, 1, Intent::Scrub});
            const auto clock = Clock(2, c.rig.output->null->SampleFrame());
            CHECK(c.rig.frontend->PrerollClip(clip, 99, 2, clock).HasError());
            auto stale = clip;
            stale.pitch = 2;
            CHECK(c.rig.frontend->PrerollClip(stale, 100, 2, clock).HasError());
            const auto asset = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000001").Value();
            const Cinematic::SequenceMediaBinding binding{{dialogue.track, 1}, asset, {1000, 1}};
            Cinematic::SequenceClipSample sample{binding.track, {asset, Cinematic::SequenceReferenceKind::AudioClip}, 3};
            sample.audio = Cinematic::SequenceAudioKey{clip.key, clip.gain, clip.pitch, false};
            CHECK(Cinematic::PrerollSequenceAudio(sample, binding, *c.rig.frontend, clip, 2, clock).HasError());
            sample.audio->loop = true;
            auto other = binding;
            ++other.track.generation;
            CHECK(Cinematic::PrerollSequenceAudio(sample, other, *c.rig.frontend, clip, 2, clock).HasError());
            const auto position = Cinematic::PrerollSequenceAudio(sample, binding, *c.rig.frontend, clip, 2, clock);
            REQUIRE(position.HasValue());
            REQUIRE(position.Value().status == AudioCommandStagingStatus::Ok);
            c.Render();
            c.Expect(position.Value().sequence);
            c.Run({dialogue, 7, 2, 3, Intent::Play});
            CHECK(c.rig.output->left[8] == Catch::Approx(0.5F * std::sqrt(0.5F)));
        }

        TEST_CASE("Reverse clip seeks fade to silence before starting a single new occurrence", "[audio][frontend][cinematic]") {
            constexpr std::uint32_t ramp = 8;
            const AudioCinematicClip clip{dialogue, 7, 0, 8'000'000, 1.0F, 2.0F, true};
            // At double speed the backward seek from 3 ms to 1 ms must land at source frame 96.
            Cinema c(&clip, {[](std::span<float> pcm) {
                std::fill_n(pcm.begin() + 96, 48, -0.5F);
            }, ramp});
            const auto seek = [&](std::uint64_t generation, std::uint64_t time) {
                const auto clock = Clock(generation, c.rig.output->null->SampleFrame());
                const auto admission = c.rig.frontend->PrerollClip(clip, time, 2, clock);
                REQUIRE(admission.HasValue());
                c.Render();
                c.Expect(admission.Value().sequence);
                for (const float sample : c.rig.output->left)
                    CHECK(sample == 0.0F);
                const AudioCinematicRequest play{dialogue, clip.key, generation, 3, Intent::Play};
                c.Run(play);
                CHECK(c.Submit(play).HasError());
            };
            c.Run({dialogue, clip.key, 2, 1, Intent::Scrub});
            seek(2, 3'000'000);
            const auto &left = c.rig.output->left;
            const float pan = std::sqrt(0.5F);
            CHECK(left.back() == Catch::Approx(pan));
            c.Run({dialogue, clip.key, 3, 1, Intent::Scrub});
            for (std::uint32_t i = 0; i < ramp; ++i)
                CHECK(left[i] == Catch::Approx(pan * static_cast<float>(ramp - i - 1) / ramp));
            CHECK(left.back() == 0.0F);
            seek(3, 1'000'000);
            for (std::uint32_t i = 0; i < ramp; ++i)
                CHECK(left[i] == Catch::Approx(-0.5F * pan * static_cast<float>(i + 1) / ramp));
            CHECK(left.back() == Catch::Approx(-0.5F * pan));
        }

        /** @brief Sample the same nested take as the event dispatcher, including its animation sibling. */
        Cinematic::SequenceClipSample DialogueAt(const Cinematic::CompositeClipPlan &plan, std::uint64_t frame) {
            std::array<Cinematic::CompositeClipSlot, 3> slots{};
            REQUIRE(plan.Sample(frame, slots).HasValue());
            REQUIRE(slots[1].sample);
            REQUIRE(slots[2].sample);
            CHECK(slots[1].sample->frame == frame * 2);
            CHECK(slots[1].sample->frame == slots[2].sample->frame);
            return *slots[1].sample;
        }

        /** @brief Check every output sample across a ramp, including the steady part of the block. */
        void CheckDialogueRamp(const Cinema &cinema, float from, float to) {
            const auto &output = *cinema.rig.output;
            for (std::size_t i = 0; i < output.left.size(); ++i) {
                CAPTURE(i);
                const auto weight = std::min(1.0F, static_cast<float>(i + 1) / 8.0F);
                const auto expected = std::lerp(from, to, weight);
                CHECK(output.left[i] == Catch::Approx(expected));
                CHECK(output.right[i] == Catch::Approx(expected));
            }
        }

        TEST_CASE("Nested dialogue follows reverse and repeated seeks without a second voice start", "[audio][frontend][cinematic]") {
            const auto plan = Cinematic::MediaTestSupport::NestedMediaPlan({10, 1});
            const auto first = DialogueAt(plan, 0);
            const Cinematic::SequenceMediaBinding binding{first.track, first.reference.asset, {48, 1}};
            const auto clip = Cinematic::ResolveSequenceAudioClip(first, binding, dialogue, 8'000'000);
            REQUIRE(clip.HasValue());
            // Each three parent frames advance by 125 ms, or 5 ms modulo the 8 ms loop.
            Cinema c(&clip.Value(), {[](std::span<float> pcm) {
                std::fill_n(pcm.begin(), 48, 0.125F);
                std::fill_n(pcm.begin() + 96, 48, -0.5F);
                std::fill_n(pcm.begin() + 240, 48, 0.75F);
                std::fill_n(pcm.begin() + 336, 48, -0.25F);
            }, 8});
            constexpr std::array levels{0.125F, 0.75F, -0.5F, -0.25F};
            std::uint64_t generation = 1;
            float previous = 0;
            for (const auto index : {0U, 1U, 2U, 3U, 2U, 1U, 0U, 3U, 3U}) {
                CAPTURE(index, generation);
                const auto sample = DialogueAt(plan, 3 * index);
                c.Run({dialogue, clip.Value().key, ++generation, 1, Intent::Scrub});
                CheckDialogueRamp(c, previous, 0);
                const auto clock = Clock(generation, c.rig.output->null->SampleFrame());
                const auto staged = Cinematic::PrerollSequenceAudio(sample, binding, *c.rig.frontend, clip.Value(), 2, clock);
                REQUIRE(staged.HasValue());
                REQUIRE(staged.Value().status == AudioCommandStagingStatus::Ok);
                c.Render();
                c.Expect(staged.Value().sequence);
                CheckDialogueRamp(c, 0, 0);
                const AudioCinematicRequest play{dialogue, clip.Value().key, generation, 3, Intent::Play};
                c.Run(play);
                CHECK(c.Submit(play).HasError());
                previous = levels[index] * 0.75F * std::sqrt(0.5F);
                CheckDialogueRamp(c, 0, previous);
            }
        }

        TEST_CASE("Resolved audio keys require resident duration and the exact track", "[audio][frontend][cinematic]") {
            const auto asset = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000001").Value();
            const Cinematic::SequenceMediaBinding binding{{dialogue.track, 1}, asset, {1000, 1}};
            const Cinematic::SequenceClipSample sample{binding.track,
                                                       {asset, Cinematic::SequenceReferenceKind::AudioClip},
                                                       3,
                                                       Cinematic::SequenceAudioKey{7, 0.5F, 1.0F, true}};
            CHECK(Cinematic::ResolveSequenceAudioClip(sample, binding, dialogue, 0).HasError());
            auto stale = dialogue;
            ++stale.track;
            CHECK(Cinematic::ResolveSequenceAudioClip(sample, binding, stale, 2'000'000).HasError());
            const auto clip = Cinematic::ResolveSequenceAudioClip(sample, binding, dialogue, 2'000'000);
            REQUIRE(clip.HasValue());
            CHECK(clip.Value() == AudioCinematicClip{dialogue, 7, 0, 2'000'000, 0.5F, 1.0F, true});
            Cinema c(&clip.Value());
            c.Run({dialogue, 7, 1, 1, Intent::Play});
            for (unsigned block = 0; block < 35; ++block)
                c.Render();
            CHECK(c.rig.output->left[8] == Catch::Approx(0.5F * std::sqrt(0.5F)));
        }

        TEST_CASE("A non-looping cinematic key overrides the resident voice loop at natural EOF", "[audio][frontend][cinematic]") {
            const AudioCinematicClip clip{dialogue, 7, 0, 10'666'666, 1.0F, 1.0F, false};
            Cinema c(&clip);
            c.Run({dialogue, 7, 1, 1, Intent::Play});
            REQUIRE(c.rig.output->left[8] > 0);
            for (unsigned block = 0; block < 34; ++block)
                c.Render();
            CHECK(c.rig.output->left[8] == 0);
        }

        TEST_CASE("Cinematic scrub cancels a callback-retained start and gates dialogue until acknowledged preroll",
                  "[audio][frontend][cinematic]") {
            Cinema c(nullptr, {QuietIntro});
            REQUIRE(c.rig.frontend->Transport({c.rig.frontend->Snapshot().voice, AudioVoiceControl::Start}).HasError());
            const auto future = c.Stage({dialogue, 1, 1, 1, Intent::Play, 1'000'000});
            c.Render();
            CHECK(c.rig.output->left[8] == 0);
            REQUIRE(c.rig.frontend->Snapshot().pendingOperations == 1);
            const auto hold = c.Stage({dialogue, 2, 2, 1, Intent::Scrub});
            CHECK(c.Submit({dialogue, 2, 2, 2, Intent::Preroll}).HasError());
            c.Render();
            c.Expect(future, Disposition::Cancelled);
            c.Expect(hold);
            CHECK(c.Submit({dialogue, 2, 2, 2, Intent::Play}).HasError());
            const auto position = c.Stage({dialogue, 2, 2, 2, Intent::Preroll, 0, 1'000'000});
            c.Render();
            CHECK(c.rig.output->left[8] == 0);
            CHECK(c.Submit({dialogue, 2, 2, 3, Intent::Play}).HasError());
            c.Expect(position);
            c.Run({dialogue, 2, 2, 3, Intent::Play});
            CHECK(c.rig.output->left[8] == Catch::Approx(std::sqrt(0.5F)));
            CHECK(c.Submit({dialogue, 2, 1, 4, Intent::Play}).HasError());
            CHECK(c.Submit({dialogue, 2, 2, 3, Intent::Play}).HasError());
        }

        TEST_CASE("Cinematic seek discards an already published pause and fails closed on unsupported media positions",
                  "[audio][frontend][cinematic]") {
            Cinema c;
            c.Run({dialogue, 1, 1, 1, Intent::Play});
            const auto pause = c.Stage({dialogue, 2, 1, 2, Intent::Pause, 1'000'000});
            const auto seek = c.Stage({dialogue, 3, 2, 1, Intent::Seek});
            c.Render();
            c.Expect(pause, Disposition::Cancelled);
            c.Expect(seek);
            CHECK(c.rig.output->left[8] == 0);
            const auto bad = c.Stage({dialogue, 3, 2, 2, Intent::Preroll, 0, 100'000'000});
            c.Render();
            c.Expect(bad, Disposition::Rejected);
            CHECK(c.Submit({dialogue, 4, 2, 3, Intent::Play}).HasError());
            c.Run({dialogue, 3, 2, 3, Intent::Preroll, 0, 2'000'000});
            c.Run({dialogue, 3, 2, 4, Intent::Loop, 0, 1'000'000, 3'000'000});
            c.Run({dialogue, 3, 2, 5, Intent::Play});
            CHECK(c.rig.output->left[8] > 0);
            c.Run({dialogue, 3, 2, 6, Intent::Pause});
            CHECK(c.rig.output->left[8] == 0);
            c.Run({dialogue, 3, 2, 7, Intent::Play});
            CHECK(c.rig.output->left[8] > 0);
            c.Run({dialogue, 3, 2, 8, Intent::Cut});
            CHECK(c.rig.output->left[8] == 0);
        }

        TEST_CASE("Cinematic frontend preserves equal-frame order and rejects stale or non-boundary keys", "[audio][frontend][cinematic]") {
            Cinema c;
            auto replaced = dialogue;
            ++replaced.revision;
            CHECK(c.Submit({replaced, 3, 1, 1, Intent::Play}).HasError());
            CHECK(c.Submit({dialogue, 3, 1, 1, Intent::Play, 101'000'000}).HasError());
            CHECK(c.Submit({dialogue, 3, 1, 1, Intent::Play, 100'000}).HasError());
            const auto position = c.Stage({dialogue, 3, 1, 1, Intent::Loop, 1'000'000, 0, 1'000'000});
            const auto play = c.Stage({dialogue, 4, 1, 2, Intent::Play, 1'000'000});
            CHECK(c.Submit({dialogue, 5, 1, 3, Intent::Pause}).HasError());
            for (int i = 0; i < 3; ++i) {
                c.Render();
                CHECK(c.rig.output->left[8] == 0);
            }
            c.Render();
            c.Expect(position);
            c.Expect(play);
            CHECK(c.rig.output->left[8] > 0);
        }

        TEST_CASE("A newer cinematic generation cannot rewind the device clock to cancel pending work", "[audio][frontend][cinematic]") {
            Cinema c;
            c.Render();
            const auto play = c.Stage({dialogue, 1, 1, 1, Intent::Play, 1'000'000});
            const AudioCinematicRequest hold{dialogue, 2, 2, 1, Intent::Seek};
            CHECK(c.rig.frontend->ScheduleCinematic(hold, Clock(2, 0)).HasError());

            SECTION("the original future start survives a stale hold") {
                for (int i = 0; i < 4; ++i)
                    c.Render();
                c.Expect(play);
                CHECK(c.rig.output->left[8] > 0);
            }
            SECTION("the same hold at the current boundary supersedes the future target") {
                const auto seek = c.Stage(hold);
                c.Render();
                c.Expect(play, Disposition::Cancelled);
                c.Expect(seek);
                CHECK(c.rig.output->left[8] == 0);
            }
        }

        TEST_CASE("Cinematic scrub fences obsolete work even when ingress is full and requires hold retry",
                  "[audio][frontend][cinematic]") {
            Cinema c;
            c.Render();
            std::array<std::uint64_t, 3> accepted{};
            for (std::size_t index = 0; index < accepted.size(); ++index) {
                const auto admitted = c.Submit({dialogue, 1, 1, index + 1, Intent::Play});
                REQUIRE(admitted.HasValue());
                REQUIRE(admitted.Value().status == AudioCommandStagingStatus::Ok);
                accepted[index] = admitted.Value().sequence;
            }
            const auto retry = c.Submit({dialogue, 2, 2, 1, Intent::Scrub});
            REQUIRE(retry.HasValue());
            CHECK(retry.Value().status == AudioCommandStagingStatus::OrdinaryFull);
            CHECK(c.Submit({dialogue, 1, 1, 4, Intent::Play}).HasError());
            CHECK(c.Submit({dialogue, 2, 2, 2, Intent::Preroll}).HasError());
            c.Render();
            CHECK(c.rig.output->left[8] == 0);
            for (const auto id : accepted)
                c.Expect(id, Disposition::Cancelled);
            c.Run({dialogue, 2, 2, 1, Intent::Scrub});
            c.Run({dialogue, 2, 2, 2, Intent::Preroll});
            c.Run({dialogue, 2, 2, 3, Intent::Play});
            CHECK(c.rig.output->left[8] > 0);
        }

        TEST_CASE("Cinematic late playback rejects missed callback and seek replaces a pending future cut",
                  "[audio][frontend][cinematic]") {
            Cinema c;
            const auto late = c.Submit({dialogue, 2, 1, 1, Intent::Play});
            REQUIRE(late.HasValue());
            REQUIRE(c.rig.output->null->AdvanceCallback().HasValue());
            c.Render();
            c.Expect(late.Value().sequence, Disposition::Rejected);
            CHECK(c.rig.output->left[8] == 0);
            const auto cut = c.Stage({dialogue, 2, 1, 2, Intent::Cut, 1'000'000});
            const auto seek = c.Stage({dialogue, 3, 2, 1, Intent::Seek});
            c.Render();
            c.Expect(cut, Disposition::Cancelled);
            c.Expect(seek);
        }

        TEST_CASE("Closing a cinematic frontend retires deferred work without another rendering callback", "[audio][frontend][cinematic]") {
            Cinema c;
            const auto future = c.Stage({dialogue, 1, 1, 1, Intent::Play, 1'000'000});
            c.Render();
            c.rig.Retire();
            CHECK(c.rig.frontend->Snapshot().phase == AudioFrontendPhase::Closed);
            c.Expect(future, Disposition::Cancelled);
            CHECK(c.rig.frontend->Snapshot().pendingOperations == 0);
        }

        TEST_CASE("Cinematic offline handoff retains source-time loop boundaries independently of export rate",
                  "[audio][frontend][cinematic]") {
            for (const auto kind : {AudioCinematicKind::Stem, AudioCinematicKind::Cue, AudioCinematicKind::Dialogue}) {
                auto lane = dialogue;
                lane.kind = kind;
                AudioCinematicRequest key{lane, 9, 1, 1, Intent::Loop, 30'000'000, 10'000'000, 20'000'000};
                const auto event = AudioFrontend::PrepareCinematicEvent(key, Clock(1, 0), Expected(), 44'100);
                REQUIRE(event.HasValue());
                CHECK(event.Value().sampleFrame == 1440);
                CHECK(event.Value().request.lane == lane);
                CHECK(event.Value().loop.begin == 441);
                CHECK(event.Value().loop.end == 882);
                CHECK(AudioFrontend::PrepareCinematicEvent(key, Clock(2, 0), Expected(), 44'100).HasError());
                key.loopEndNanoseconds = key.positionNanoseconds + 1;
                CHECK(AudioFrontend::PrepareCinematicEvent(key, Clock(1, 0), Expected(), 44'100).HasError());
                key.loopEndNanoseconds = std::numeric_limits<std::uint64_t>::max();
                CHECK(AudioFrontend::PrepareCinematicEvent(key, Clock(1, 0), Expected(), 44'100).HasError());
            }
        }
    }  // namespace
}  // namespace Horo::Tests::VoiceRenderFixture
