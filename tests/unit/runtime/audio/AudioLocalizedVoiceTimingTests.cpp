#include "AudioRepeatedPlaybackTestFixture.h"
#include "AudioVoiceRenderTestFixture.h"
#include "Horo/Audio/AudioLocalizedVoiceTiming.h"

namespace Horo::Tests::VoiceRenderFixture {
    namespace {
        using Status = AudioLocalizedTimingStatus;

        /** @brief Pin the producer's resolved identity, independent cue IDs and actual transport epoch. */
        struct TimingRig final {
            AudioDialogueContext context{Scope, IdOf<AudioBusId>(5), 17, 3, 5, 1, 2, 48'000};
            AudioDialogueLine line{{17, 1}, RepeatedPlaybackTest::Clip(1), 3, 5, {Owner, 1, 1}};
            AudioSampleClock clock{Owner, Scope.epoch, 1, 2, 100, 48'000, {1, 0}};
            std::array<AudioLocalizedCueMarker, 3> markers{{{line.cue, 0, true, 30}, {{17, 2}, 1}, {{17, 3}, 1, false, 44}}};
            AudioResolvedTimingTrack track{line.clip.Asset(), 3, 5, markers};
            AudioLocalizedVoiceTiming timing;

            /** @brief Build valid start evidence for identity and clock rejection tests. */
            AudioDialogueTiming Start() const {
                return {AudioDialogueTimingKind::Started, line.cue, line.clip, line.voice, clock};
            }
        };

        TEST_CASE("Localized timing projects real silent dialogue evidence onto independent semantic cue IDs",
                  "[audio][dialogue][localized]") {
            Rig rig;
            TimingRig test;
            test.line.voice = rig.voice->Voice();
            REQUIRE(test.timing.Prepare(test.context, test.line, test.track) == Status::Prepared);
            test.markers.fill({});  // Preparation must not retain producer-owned storage.
            AudioDialogueLane lane{test.context};
            const AudioVoiceAdmissionRequest admission{Owner, 1, AudioConcurrencyMode::RejectNew, {2, 100}};
            const auto admitted = lane.Submit(test.line, *rig.registry, admission);
            REQUIRE(admitted.HasValue());
            REQUIRE(admitted.Value().action == AudioDialogueAction::Start);
            auto route = *admitted.Value().route;
            route.source.playback.gain = 0.0F;
            REQUIRE(rig.voice->Apply(rig.Publish(route)) == nullptr);
            rig.Apply(admitted.Value().command->payload);
            const auto rendered = rig.voice->Render(16);
            REQUIRE(rendered.error == nullptr);
            CHECK(rendered.input.samples.planes[0][8] == 0.0F);
            rig.voice->EndBlock();
            const auto snapshot = rig.registry->Snapshot(test.line.voice).Value();
            const auto start = lane.Observe(snapshot, test.clock);
            REQUIRE(start.has_value());
            const auto batch = test.timing.Observe(*start, 73);
            REQUIRE(batch.status == Status::Observed);
            REQUIRE(batch.captionCount == 1);
            REQUIRE(batch.visualCount == 1);
            CHECK(batch.captions[0].id == test.line.cue);
            CHECK(batch.captions[0].observedStartTick == 73);
            CHECK(batch.visuals[0].visualCue == 30);
            CHECK(test.timing.Observe(*start, 73).status == Status::Stale);

            test.clock.sampleFrame = 108;
            const auto phoneme = lane.Observe(snapshot, test.clock, AudioDialoguePhoneme{1, 9});
            REQUIRE(phoneme.has_value());
            CHECK(test.timing.Observe(*phoneme, 72).status == Status::Stale);
            const auto next = test.timing.Observe(*phoneme, 74);
            REQUIRE(next.captionCount == 1);
            REQUIRE(next.visualCount == 1);
            CHECK(next.captions[0].id == Accessibility::CaptionCueId{17, 2});
            CHECK(next.visuals[0].cue == Accessibility::CaptionCueId{17, 3});
            CHECK(next.visuals[0].visualCue == 44);
            CHECK(next.visuals[0].observedTick == 74);
            CHECK(test.timing.Observe(*phoneme, 74).status == Status::Stale);
        }

        TEST_CASE("Localized timing requires exact resolved media and a bounded unambiguous track", "[audio][dialogue][localized]") {
            TimingRig test;
            auto track = test.track;
            track.asset = {};
            CHECK(test.timing.Prepare(test.context, test.line, track) == Status::Invalid);
            track.asset = RepeatedPlaybackTest::Clip(2).Asset();
            CHECK(test.timing.Prepare(test.context, test.line, track) == Status::Stale);
            track = test.track;
            ++track.localeRevision;
            CHECK(test.timing.Prepare(test.context, test.line, track) == Status::Stale);
            track = test.track;
            ++track.contentRevision;
            CHECK(test.timing.Prepare(test.context, test.line, track) == Status::Stale);
            std::array<AudioLocalizedCueMarker, Accessibility::MaximumCaptionCues + 1> markers{};
            track = test.track;
            track.markers = markers;
            CHECK(test.timing.Prepare(test.context, test.line, track) == Status::Capacity);
            test.markers[2].cue = test.line.cue;
            CHECK(test.timing.Prepare(test.context, test.line, test.track) == Status::Invalid);
            test.markers[2].cue = {17, 3};
            REQUIRE(test.timing.Prepare(test.context, test.line, test.track) == Status::Prepared);
            CHECK(test.timing.Prepare(test.context, test.line, test.track) == Status::Stale);
        }

        TEST_CASE("Localized timing skips missed boundaries and closes once on a paused cancellation", "[audio][dialogue][localized]") {
            TimingRig test;
            REQUIRE(test.timing.Prepare(test.context, test.line, test.track) == Status::Prepared);
            auto event = test.Start();
            ++event.clock.discontinuityRevision;
            CHECK(test.timing.Observe(event, 0).status == Status::Stale);
            event = test.Start();
            ++event.voice.generation;
            CHECK(test.timing.Observe(event, 0).status == Status::Stale);
            REQUIRE(test.timing.Observe(test.Start(), 0).status == Status::Observed);
            event = test.Start();
            event.kind = AudioDialogueTimingKind::Phoneme;
            event.phoneme = AudioDialoguePhoneme{2, 12};
            const auto skipped = test.timing.Observe(event, 1);
            CHECK(skipped.missed == 2);
            CHECK(skipped.captionCount == 0);
            CHECK(skipped.visualCount == 0);
            event = test.Start();
            event.kind = AudioDialogueTimingKind::Terminal;
            event.clock.state = AudioSampleClockState::Paused;
            event.terminal = AudioVoiceTerminalReason::Cancelled;
            CHECK(test.timing.Observe(event, 1).status == Status::Closed);
            CHECK(test.timing.Observe(test.Start(), 2).status == Status::Closed);
        }

        TEST_CASE("Localized cues reject stale clock observations without consuming phonemes or closing timing",
                  "[audio][dialogue][localized]") {
            TimingRig test;
            REQUIRE(test.timing.Prepare(test.context, test.line, test.track) == Status::Prepared);
            REQUIRE(test.timing.Observe(test.Start(), 10).status == Status::Observed);
            auto event = test.Start();
            event.kind = AudioDialogueTimingKind::Phoneme;
            event.phoneme = AudioDialoguePhoneme{1, 9};
            ++event.clock.sampleFrame;
            ++event.clock.observedAt.clockDomain;
            const auto foreign = test.timing.Observe(event, 11);
            CHECK(foreign.status == Status::Stale);
            CHECK(foreign.captionCount == 0);
            CHECK(foreign.visualCount == 0);

            event.clock.observedAt = {test.clock.observedAt.clockDomain, 100};
            const auto fresh = test.timing.Observe(event, 11);
            CHECK(fresh.captionCount == 1);
            CHECK(fresh.visualCount == 1);
            event.kind = AudioDialogueTimingKind::Terminal;
            event.phoneme.reset();
            event.terminal = AudioVoiceTerminalReason::Cancelled;
            event.clock.state = AudioSampleClockState::Paused;
            event.clock.observedAt.nanoseconds = 99;
            CHECK(test.timing.Observe(event, 11).status == Status::Stale);
            event.clock.observedAt.nanoseconds = 100;
            CHECK(test.timing.Observe(event, 11).status == Status::Closed);
        }

        TEST_CASE("Full localized marker batches retain stable ordering without allocation", "[audio][dialogue][localized]") {
            TimingRig test;
            std::array<AudioLocalizedCueMarker, Accessibility::MaximumCaptionCues> markers{};
            for (std::size_t i = 0; i < markers.size(); ++i)
                markers[i] = {{17, i + 1}, 0, true, 31};
            test.track.markers = markers;
            const auto start = test.Start();
            const auto allocations = AllocationProbe::Count();
            const auto frees = AllocationProbe::FreeCount();
            const auto prepared = test.timing.Prepare(test.context, test.line, test.track);
            const auto observed = test.timing.Observe(start, 0);
            const auto allocationEnd = AllocationProbe::Count();
            const auto freeEnd = AllocationProbe::FreeCount();
            REQUIRE(prepared == Status::Prepared);
            REQUIRE(observed.captionCount == markers.size());
            REQUIRE(observed.visualCount == markers.size());
            CHECK(allocationEnd == allocations);
            CHECK(freeEnd == frees);
            for (std::size_t i = 0; i < markers.size(); ++i) {
                CHECK(observed.captions[i].id == markers[i].cue);
                CHECK(observed.visuals[i].cue == markers[i].cue);
            }
        }
    }  // namespace
}  // namespace Horo::Tests::VoiceRenderFixture
