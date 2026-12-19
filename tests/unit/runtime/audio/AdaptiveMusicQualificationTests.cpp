#include "AllocationProbe.h"
#include "AudioStreamingTestFixture.h"
#include "Horo/Audio/AdaptiveMusicCheckpoint.h"
#include "Horo/Audio/AdaptiveMusicRemix.h"
#include "Horo/Audio/AdaptiveMusicSequence.h"
#include "Horo/Audio/AudioMusicClock.h"
#include "Horo/Audio/AudioMusicStemGroup.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Horo::Audio {
    namespace {
        using Transition = AudioMusicTransitionStatus;
        using Checkpoint = AdaptiveMusicCheckpointStatus;
        using Playback = AudioMusicPlaybackStatus;
        using Automation = AudioAutomationStatus;
        constexpr AudioMusicTarget Bar{AudioMusicQuantization::Bar, AudioMusicSegment::Intro};

        template <class Id> Id Stable(const std::uint64_t number) {
            return Id::Create(number).Value();
        }

        /** @brief Two states share synchronized layers. Musical choices and media are independent of live runtime identity. */
        struct Score final {
            AudioRuntimeId owner = Stable<AudioRuntimeId>(1);
            AudioMusicTimeline timeline{{owner, 3, 5}, 12, {owner, 7, {owner, 1, 2}}, 8, 6, 48'000};
            AdaptiveMusicStateId entry = Stable<AdaptiveMusicStateId>(1);
            AdaptiveMusicStateId other = Stable<AdaptiveMusicStateId>(2);
            AdaptiveMusicSegmentId segment = Stable<AdaptiveMusicSegmentId>(7);
            AdaptiveMusicStemId melody = Stable<AdaptiveMusicStemId>(6);
            AdaptiveMusicStemId bass = Stable<AdaptiveMusicStemId>(8);
            AudioParameterId intensity = Stable<AudioParameterId>(24);
            AdaptiveMusicDefinition definition;
            AdaptiveMusicMedia media{segment, 10, AdaptiveMusicMarker{9, 1}};

            Score() {
                definition.id = AdaptiveMusicDefinitionId::Create(StreamingTests::Asset(3)).Value();
                definition.revision = timeline.definitionRevision;
                definition.entry = entry;
                definition.states = {{entry, segment}, {other, segment}};
                definition.parameters = {{intensity, 0, 1, 0}};
                const auto first = AudioClipId::Create(StreamingTests::Asset(1)).Value();
                const auto second = AudioClipId::Create(StreamingTests::Asset(2)).Value();
                definition.segments = {{segment, {{melody, first, 1, 4, 1.0F}, {bass, second, 4, 7, 0.5F}}}};
                constexpr auto next = AudioMusicFallback::NextBoundary;
                definition.rules = {{Stable<AdaptiveMusicRuleId>(1), entry, entry, Bar, next, 1, 0, {}, 1},
                                    {Stable<AdaptiveMusicRuleId>(2), entry, other, Bar, next, 1, 0, {}, 3},
                                    {Stable<AdaptiveMusicRuleId>(3), other, entry, Bar, next, 1, 0, {}, 1}};
            }

            AudioSampleClock Clock(const std::uint64_t frame) const {
                return {owner, timeline.scope.epoch, timeline.clockGeneration, timeline.discontinuityRevision, frame, 48'000, {1, 0}};
            }

            /** @brief New decoded trim offsets move the stable marker from frame one to frame two. */
            AdaptiveMusicRestoreContext Reload(const AdaptiveMusicCheckpoint &checkpoint) {
                owner = Stable<AudioRuntimeId>(61);
                timeline = {{owner, 1, 1}, ++definition.revision, {owner, 1, {owner, 2, 1}}, 1, 1, 48'000};
                auto &stems = definition.segments.front().stems;
                ++stems[0].begin;
                ++stems[0].end;
                --stems[1].begin;
                --stems[1].end;
                ++media.contentRevision;
                media.marker->frame = 2;
                const AdaptiveMusicBinding destination{definition.revision, checkpoint.binding.state, segment, media.contentRevision};
                return {timeline, media, true, AdaptiveMusicMigration{checkpoint.binding, destination}};
            }
        };

        TEST_CASE("Cancelled adaptive branches do not perturb a long fractional score", "[audio][music][adaptive-qualification]") {
            Score score;
            constexpr std::array targets{Bar};
            constexpr std::uint32_t tempo = 500'001;
            constexpr std::array tempos{AudioMusicTempo{{}, tempo}};
            const AudioMusicTempoMap map{score.timeline, 17, tempos};
            AudioMusicTransitionScheduler scheduler(score.timeline);
            AdaptiveMusicSequence committed(score.definition, 5489);
            auto uninterrupted = committed;
            auto clock = score.Clock(map.originSampleFrame);
            std::uint32_t changes{};
            for (std::uint32_t index = 0; index < 512; ++index) {
                const auto bar = index * 128U;
                const std::array points{AudioMusicPoint{{bar}, Bar}, AudioMusicPoint{{bar + 128}, Bar}};
                std::array<AudioMusicBoundary, 2> boundaries{};
                REQUIRE(MapAudioMusicBoundaries(map, clock, points, boundaries) == AudioMusicClockStatus::Mapped);
                REQUIRE(boundaries.front().sampleFrame == clock.sampleFrame);
                const auto expected = map.originSampleFrame + (bar + 128ULL) * 4 * tempo * score.timeline.sampleRate / 1'000'000;
                const auto reference = uninterrupted.Advance(score.definition, index, targets);
                REQUIRE(reference.status == AdaptiveMusicSequenceStatus::Selected);
                auto candidate = committed;
                const auto step = candidate.Advance(score.definition, index, targets);
                REQUIRE(step == reference);
                const auto slot = static_cast<std::uint32_t>(step.destination.Value());
                const std::array commands{AudioCommand{score.timeline.scope, AudioStartVoiceCommand{{score.owner, slot, index + 1}}}};
                AudioMusicTransitionRequest request{{score.timeline, 2ULL * index + 1},
                                                    step.policy.target,
                                                    clock.sampleFrame,
                                                    step.policy.prefetchFrames,
                                                    step.policy.fallback};
                const auto rejected = request.id;
                REQUIRE(scheduler.Schedule(clock, request, boundaries, commands).status == Transition::DeferredPrefetch);
                ++request.id.sequence;
                REQUIRE(scheduler.Schedule(clock, request, boundaries, commands).status == Transition::Busy);
                REQUIRE(scheduler.Cancel(rejected) == Transition::Cancelled);
                candidate = committed;
                REQUIRE(candidate.Advance(score.definition, index, targets) == step);
                ScheduledAudioCommandBatch batch{};
                const auto scheduled = scheduler.Schedule(clock, request, boundaries, commands);
                REQUIRE(scheduled.status == Transition::DeferredPrefetch);
                REQUIRE(scheduled.sampleFrame == expected);
                REQUIRE(scheduler.Handoff(rejected, clock, batch) == Transition::Stale);
                clock.state = AudioSampleClockState::Paused;
                REQUIRE(scheduler.Handoff(request.id, clock, batch) == Transition::Paused);
                REQUIRE(batch.commandCount == 0);
                clock = score.Clock(expected);
                REQUIRE(scheduler.Handoff(request.id, clock, batch) == Transition::HandedOff);
                REQUIRE(batch.target.sampleFrame == expected);
                REQUIRE(batch.commandCount == 1);
                REQUIRE(std::get<AudioStartVoiceCommand>(batch.commands[0].payload).voice.slot == slot);
                changes += committed.Current() != candidate.Current();
                committed = candidate;
            }
            REQUIRE(changes > 0);
            REQUIRE(changes < 512);
            REQUIRE(clock.sampleFrame > std::numeric_limits<std::uint32_t>::max());
        }

        /** @brief Independent gain lanes before summation. New owners receive new addresses after a reload. */
        AdaptiveMusicRemix GainLanes(const Score &score) {
            const auto lane = [&](const std::uint64_t bus) {
                AudioParameterAddress address{};
                address.kind = AudioParameterTargetKind::Bus;
                address.owner = score.owner;
                address.bus = Stable<AudioBusId>(bus);
                address.bindingGeneration = score.timeline.transport.generation;
                address.parameter = Stable<AudioParameterId>(31);
                return address;
            };
            return {score.definition.id,
                    score.timeline,
                    score.other,
                    0,
                    {},
                    2,
                    {{score.melody, lane(1), score.intensity, {}, 8}, {score.bass, lane(2), {}, {{score.intensity, 0.5F, 1}}, 8}}};
        }

        void BindLanes(AudioParameterAutomation &engine, const AdaptiveMusicRemix &remix) {
            for (const auto &layer : remix.layers)
                REQUIRE(engine.Bind({layer.gain, 0, 1, 0, 0.25F}) == Automation::Ok);
            REQUIRE(engine.Seal() == Automation::Ok);
        }

        TEST_CASE("Rapid intensity replacements stay bounded and only saved intent enters a fresh automation epoch",
                  "[audio][music][adaptive-qualification]") {
            Score score;
            const auto remix = GainLanes(score);
            auto clock = score.Clock(0);
            AudioParameterAutomation engine(clock, score.timeline.scope.scene);
            BindLanes(engine, remix);
            ScheduledAudioCommandBatch batch{};
            std::array values{AdaptiveMusicValue{score.intensity, 0}};
            float expected{};
            for (std::uint64_t frame = 0; frame < 2 * MaximumAudioAutomationRequests; ++frame) {
                clock.sampleFrame = frame;
                const AdaptiveMusicRemixRequest request{score.timeline, score.other, frame, 2 * frame + 1};
                expected = static_cast<float>(std::lerp(static_cast<double>(expected), static_cast<double>(values[0].value), 0.125));
                values[0].value = static_cast<float>(frame % 2);
                REQUIRE(BuildAdaptiveMusicRemix(score.definition, remix, request, values, batch) == AdaptiveMusicRemixStatus::Ready);
                REQUIRE(engine.Advance(clock) == Automation::Ok);
                Automation applied, advanced;
                std::size_t allocations{};
                {
                    Tests::AllocationProbe::ScopedMeasurement measurement;
                    applied = engine.ApplyBatch(batch);
                    advanced = engine.Advance(clock);
                    allocations = measurement.Snapshot().requests;
                }
                REQUIRE(allocations == 0);
                REQUIRE(applied == Automation::Ok);
                REQUIRE(advanced == Automation::Ok);
                float observed{};
                REQUIRE(engine.Value(remix.layers.front().gain, observed) == Automation::Ok);
                REQUIRE(observed == expected);
                if (frame > 0)
                    REQUIRE_FALSE(engine.HasRequest(request.firstRequestId - 2));
            }

            AdaptiveMusicCheckpoint saved{};
            REQUIRE(CaptureAdaptiveMusic(score.definition, score.other, score.media, 4, values, AdaptiveMusicResumePolicy::Exact, saved) ==
                    Checkpoint::Captured);
            const auto context = score.Reload(saved);
            AdaptiveMusicResume resume{};
            REQUIRE(RestoreAdaptiveMusic(score.definition, saved, context, resume) == Checkpoint::Migrated);
            const auto lanes = GainLanes(score);
            auto freshClock = score.Clock(clock.sampleFrame);
            AudioParameterAutomation fresh(freshClock, resume.timeline.scope.scene);
            BindLanes(fresh, lanes);
            REQUIRE(fresh.ApplyBatch(batch) == Automation::StaleClock);
            const AdaptiveMusicRemixRequest request{resume.timeline, resume.progress.binding.state, freshClock.sampleFrame, 1};
            const auto restored = std::span{resume.progress.values}.first(resume.progress.valueCount);
            REQUIRE(BuildAdaptiveMusicRemix(score.definition, lanes, request, restored, batch) == AdaptiveMusicRemixStatus::Ready);
            REQUIRE(fresh.ApplyBatch(batch) == Automation::Ok);
            freshClock.sampleFrame += 8;
            REQUIRE(fresh.Advance(freshClock) == Automation::Ok);
            float gain{};
            REQUIRE(fresh.Value(lanes.layers.front().gain, gain) == Automation::Ok);
            REQUIRE(gain == 1.0F);
            REQUIRE(fresh.Value(lanes.layers.back().gain, gain) == Automation::Ok);
            REQUIRE(gain == 0.5F);
        }

        /** @brief A deliberately short second ring limits the common prefix even when the first ring remains full. */
        struct StemPair final {
            JobSystem jobs{{.workerCount = 1}};
            StreamingTests::PackageFixture package;
            std::shared_ptr<AudioStreamingService> service{StreamingTests::Service(jobs, package)};
            std::array<AudioMusicStem, 2> layers{};
            static constexpr std::array capacity{8U, 4U};

            AudioMusicStemGroup Prepare(const Score &score) {
                const auto &stems = score.definition.segments.front().stems;
                for (std::size_t index = 0; index < layers.size(); ++index) {
                    const auto &stem = stems[index];
                    auto request = StreamingTests::Request(stem.clip.Asset().Bytes().back());
                    request.decoder.seekable = true;
                    request.ringFrames = request.lookaheadFrames = capacity[index];
                    const auto handle = service->Admit(request);
                    REQUIRE(handle.HasValue());
                    layers[index] = {handle.Value(), stem.begin, stem.end, stem.gain};
                }
                auto group = AudioMusicStemGroup::Create(service, score.timeline, layers);
                REQUIRE(group.HasValue());
                return std::move(group).Value();
            }

            void Fill() {
                for (std::size_t index = 0; index < layers.size(); ++index)
                    REQUIRE(StreamingTests::PumpUntil(*service, layers[index].stream, capacity[index]));
            }

            void Retire() {
                for (const auto &layer : layers)
                    REQUIRE(service->Retire(layer.stream).HasValue());
                REQUIRE(service->Snapshot().reservedBytes == 0);
            }
        };

        TEST_CASE("Starved stems resume the committed marker across a paused device and score replacement",
                  "[audio][music][adaptive-qualification]") {
            using enum AudioMusicOperation;
            Score score;
            StemPair streams;
            const auto original = score.timeline;
            AdaptiveMusicCheckpoint checkpoint{};
            {
                auto group = streams.Prepare(score);
                streams.Fill();
                REQUIRE(group.Apply(original, Start) == Playback::Ok);
                const auto gap = group.Render(7);
                REQUIRE(gap.status == Playback::Waiting);
                REQUIRE(gap.produced == 4);
                REQUIRE(gap.cursor.frame == 4);
                REQUIRE(gap.output.planes[0][6] == 0.0F);
                REQUIRE(group.Apply(original, Pause) == Playback::Ok);
                const auto paused = group.Render(5);
                REQUIRE(paused.produced == 0);
                REQUIRE(paused.cursor == gap.cursor);
                REQUIRE(CaptureAdaptiveMusic(score.definition, score.other, score.media, paused.cursor.frame, {},
                                             AdaptiveMusicResumePolicy::Exact, checkpoint) == Checkpoint::Captured);
                REQUIRE(group.Apply(original, Stop) == Playback::Ok);
            }
            streams.Retire();
            const auto context = score.Reload(checkpoint);
            AdaptiveMusicResume restored{};
            REQUIRE(RestoreAdaptiveMusic(score.definition, checkpoint, context, restored) == Checkpoint::Migrated);
            REQUIRE(restored.progress.binding.state == score.other);
            REQUIRE(restored.progress.loopOrdinal == 1);
            REQUIRE(restored.progress.frame == 2);
            {
                auto group = streams.Prepare(score);
                streams.Fill();
                REQUIRE(group.Apply(restored.timeline, Start) == Playback::Ok);
                REQUIRE(group.Apply(restored.timeline, Pause) == Playback::Ok);
                REQUIRE(group.Apply(original, Seek, checkpoint.frame) == Playback::Stale);
                REQUIRE(group.Apply(restored.timeline, Seek, restored.progress.frame) == Playback::Ok);
                REQUIRE(group.Apply(restored.timeline, Seek, 0) == Playback::Busy);
                streams.Fill();
                REQUIRE(group.Render(8).cursor.frame == 2);
                REQUIRE(group.Apply(restored.timeline, Resume) == Playback::Ok);
                constexpr std::array expected{5.0F, 6.5F, 8.0F};
                std::uint64_t cursor = 2;
                for (const auto frames : {7U, 1U, 3U, 8U, 4U}) {
                    streams.Fill();
                    AudioMusicRenderResult block;
                    std::size_t allocations{};
                    {
                        Tests::AllocationProbe::ScopedMeasurement measurement;
                        block = group.Render(frames);
                        allocations = measurement.Snapshot().requests;
                    }
                    REQUIRE(allocations == 0);
                    REQUIRE(block.produced == std::min(frames, 4U));
                    REQUIRE(block.status == (frames > 4 ? Playback::Waiting : Playback::Ok));
                    for (std::uint32_t index = 0; index < frames; ++index) {
                        const float value = index < block.produced ? expected[(cursor + index) % expected.size()] : 0.0F;
                        REQUIRE(block.output.planes[0][index] == value);
                        REQUIRE(block.output.planes[1][index] == value);
                    }
                    cursor += block.produced;
                    REQUIRE(block.cursor.frame == cursor);
                }
                REQUIRE(group.Apply(restored.timeline, Stop) == Playback::Ok);
            }
            streams.Retire();
            REQUIRE(streams.service->Shutdown().HasValue());
            REQUIRE(streams.package.opens.load() == streams.package.releases.load());
        }

        /** @brief Check the realized phase through the loop wrap without allocating in Render. */
        void CheckRejoinedMix(AudioMusicStemGroup &group) {
            AudioMusicRenderResult mixed;
            std::size_t allocations{};
            {
                Tests::AllocationProbe::ScopedMeasurement measurement;
                mixed = group.Render(3);
                allocations = measurement.Snapshot().requests;
            }
            CHECK(allocations == 0);
            REQUIRE(mixed.produced == 3);
            CHECK(mixed.cursor.frame == 7);
            constexpr std::array expected{6.5F, 8.0F, 5.0F};
            for (const auto *plane : mixed.output.planes)
                CHECK(std::ranges::equal(std::span(plane, mixed.produced), expected));
        }

        TEST_CASE("A virtual stem rejoins the moving loop after a paused seek to a migrated checkpoint",
                  "[audio][music][adaptive-qualification]") {
            using enum AudioMusicOperation;
            Score score;
            const auto original = score.timeline;
            AdaptiveMusicCheckpoint saved{};
            REQUIRE(CaptureAdaptiveMusic(score.definition, score.other, score.media, 4, {}, AdaptiveMusicResumePolicy::Exact, saved) ==
                    Checkpoint::Captured);
            const auto context = score.Reload(saved);
            AdaptiveMusicResume restored{};
            REQUIRE(RestoreAdaptiveMusic(score.definition, saved, context, restored) == Checkpoint::Migrated);
            REQUIRE(restored.progress.frame == 2);

            StemPair streams;
            {
                auto group = streams.Prepare(score);
                streams.Fill();
                const auto &timeline = restored.timeline;
                const auto &bass = streams.layers.back();
                REQUIRE(group.Apply(timeline, Start) == Playback::Ok);
                REQUIRE(group.Apply(timeline, Pause) == Playback::Ok);
                REQUIRE(group.SetStem(timeline, bass.stream, bass.gain, true) == Playback::Ok);
                REQUIRE(group.Apply(timeline, Seek, restored.progress.frame) == Playback::Ok);
                REQUIRE(StreamingTests::PumpUntil(*streams.service, streams.layers.front().stream, StemPair::capacity.front()));
                REQUIRE(group.Apply(timeline, Resume) == Playback::Ok);
                const auto solo = group.Render(2);
                REQUIRE(solo.produced == 2);
                CHECK(solo.output.planes[0][0] == 5.0F);
                CHECK(solo.output.planes[0][1] == 3.0F);
                REQUIRE(solo.cursor.frame == 4);

                // Phase one differs from both the old buffered start and the migrated marker at phase two.
                REQUIRE(group.SetStem(original, bass.stream, bass.gain, false) == Playback::Stale);
                REQUIRE(group.SetStem(timeline, bass.stream, bass.gain, false) == Playback::Ok);
                const auto waiting = group.Render(3);
                REQUIRE(waiting.status == Playback::Waiting);
                CHECK(waiting.produced == 0);
                CHECK(waiting.cursor == solo.cursor);
                streams.Fill();
                CheckRejoinedMix(group);
                REQUIRE(group.Apply(timeline, Stop) == Playback::Ok);
            }
            streams.Retire();
            REQUIRE(streams.service->Shutdown().HasValue());
            CHECK(streams.package.opens.load() == streams.package.releases.load());
        }
    }  // namespace
}  // namespace Horo::Audio
