#include "AudioStreamingTestFixture.h"
#include "Horo/Audio/AdaptiveMusicCheckpoint.h"
#include "Horo/Audio/AudioMusicStemGroup.h"

#include <limits>
#include <type_traits>

namespace Horo::Audio {
    namespace {
        using Status = AdaptiveMusicCheckpointStatus;
        using Policy = AdaptiveMusicResumePolicy;

        template <class Id> Id Stable(const std::uint64_t number) {
            return Id::Create(number).Value();
        }

        template <class Id> Id Asset(const std::uint8_t marker) {
            std::array<std::uint8_t, 16> bytes{};
            bytes.back() = marker;
            return Id::Create(Assets::AssetId::FromBytes(bytes)).Value();
        }

        struct Score final {
            AdaptiveMusicStateId state = Stable<AdaptiveMusicStateId>(3);
            AdaptiveMusicSegmentId segment = Stable<AdaptiveMusicSegmentId>(7);
            AudioParameterId intensity = Stable<AudioParameterId>(24);
            AudioParameterId tension = Stable<AudioParameterId>(25);
            AdaptiveMusicDefinition definition{Asset<AdaptiveMusicDefinitionId>(2),
                                               12,
                                               state,
                                               {{state, segment}},
                                               {{segment, {{Stable<AdaptiveMusicStemId>(6), Asset<AudioClipId>(1), 1, 4}}}},
                                               {{tension, -1, 1, 0.25F}, {intensity, 0, 1, 0}},
                                               {}};
            AudioRuntimeId owner = Stable<AudioRuntimeId>(37);
            AudioMusicTimeline timeline{{owner, 4, 3}, 12, {owner, 7, {owner, 1, 2}}, 8, 6, 48'000};
            AdaptiveMusicMedia media{segment, 10, AdaptiveMusicMarker{9, 1}};
            AdaptiveMusicRestoreContext context{timeline, media, true, {}};
            AdaptiveMusicCheckpoint saved{};
            AdaptiveMusicResume resume{};

            void Capture(const Policy policy = Policy::Exact, const std::uint64_t cursor = 4) {
                const std::array overrides{AdaptiveMusicValue{intensity, 0.75F}};
                REQUIRE(CaptureAdaptiveMusic(definition, state, media, cursor, overrides, policy, saved) == Status::Captured);
            }

            Status Restore() {
                return RestoreAdaptiveMusic(definition, saved, context, resume);
            }

            void Migrate() {
                ++definition.revision;
                ++context.timeline.definitionRevision;
                ++context.media.contentRevision;
                context.media.marker->frame = 2;
                const AdaptiveMusicBinding destination{definition.revision, state, segment, context.media.contentRevision};
                context.migration = AdaptiveMusicMigration{saved.binding, destination};
            }
        };

        TEST_CASE("Adaptive music snapshots own defaults and position independently of a restarted device", "[audio][music][checkpoint]") {
            STATIC_REQUIRE(std::is_trivially_copyable_v<AdaptiveMusicCheckpoint>);
            Score score;
            score.Capture();
            REQUIRE(score.saved.loopOrdinal == 1);
            REQUIRE(score.saved.frame == 1);
            REQUIRE(score.saved.marker == 9);
            REQUIRE(score.saved.valueCount == 2);
            REQUIRE(score.saved.values[0].id == score.intensity);
            REQUIRE(score.saved.values[0].value == 0.75F);
            REQUIRE(score.saved.values[1].id == score.tension);
            REQUIRE(score.saved.values[1].value == 0.25F);
            ++score.context.timeline.clockGeneration;
            ++score.context.timeline.discontinuityRevision;
            ++score.context.timeline.transport.generation;
            REQUIRE(score.Restore() == Status::Restored);
            REQUIRE(score.resume.timeline == score.context.timeline);
            REQUIRE(score.resume.seekRequired);
            REQUIRE(score.resume.progress.frame == 1);
            REQUIRE(score.resume.progress.loopOrdinal == 1);
        }

        TEST_CASE("Fresh streams reproduce the next audible frame through normal Seek and Start", "[audio][music][checkpoint]") {
            using Playback = AudioMusicPlaybackStatus;
            using enum AudioMusicOperation;
            Score score;
            JobSystem jobs{{.workerCount = 1}};
            StreamingTests::PackageFixture package;
            std::shared_ptr<AudioStreamingService> service{StreamingTests::Service(jobs, package)};
            const auto open = [&] {
                auto request = StreamingTests::Request(1);
                request.decoder.seekable = true;
                request.ringFrames = request.lookaheadFrames = 8;
                auto result = service->Admit(request);
                REQUIRE(result.HasValue());
                return result.Value();
            };
            const auto prepare = [&](const AudioStreamHandle stream, const AudioMusicTimeline &timeline) {
                const std::array layers{AudioMusicStem{stream, 1, 4}};
                auto result = AudioMusicStemGroup::Create(service, timeline, layers);
                REQUIRE(result.HasValue());
                return std::move(result).Value();
            };
            const auto original = open();
            float expected{};
            {
                auto group = prepare(original, score.timeline);
                REQUIRE(StreamingTests::PumpUntil(*service, original, 8));
                REQUIRE(group.Apply(score.timeline, Start) == Playback::Ok);
                const auto played = group.Render(4);
                REQUIRE(played.produced == 4);
                score.Capture(Policy::Exact, played.cursor.frame);
                expected = group.Render(1).output.planes[0][0];
                REQUIRE(expected == 3.0F);
                REQUIRE(group.Apply(score.timeline, Stop) == Playback::Ok);
            }
            REQUIRE(service->Retire(original).HasValue());

            const auto newOwner = Stable<AudioRuntimeId>(72);
            score.context.timeline = {{newOwner, 1, 1}, 12, {newOwner, 3, {newOwner, 2, 1}}, 1, 1, 48'000};
            REQUIRE(score.Restore() == Status::Restored);
            const auto replacement = open();
            REQUIRE(replacement != original);
            {
                const auto &plan = score.resume;
                auto group = prepare(replacement, plan.timeline);
                REQUIRE(StreamingTests::PumpUntil(*service, replacement, 8));
                REQUIRE(group.Apply(score.timeline, Seek, plan.progress.frame) == Playback::Stale);
                REQUIRE(group.Apply(plan.timeline, Seek, plan.progress.frame) == Playback::Ok);
                REQUIRE(StreamingTests::PumpUntil(*service, replacement, 8));
                REQUIRE(group.Apply(plan.timeline, Start) == Playback::Ok);
                const auto restored = group.Render(1);
                REQUIRE(restored.produced == 1);
                REQUIRE(restored.output.planes[0][0] == expected);
                REQUIRE(group.Apply(plan.timeline, Stop) == Playback::Ok);
            }
            REQUIRE(service->Retire(replacement).HasValue());
            REQUIRE(service->Shutdown().HasValue());
            REQUIRE(package.releases.load() == package.opens.load());
        }

        TEST_CASE("Migration resolves markers against new content and retains semantic parameter values", "[audio][music][checkpoint]") {
            Score score;
            score.Capture();
            score.Migrate();
            score.definition.parameters.front().defaultValue = -0.5F;
            score.definition.parameters.push_back({Stable<AudioParameterId>(26), 0, 1, 0.125F});
            REQUIRE(score.Restore() == Status::Migrated);
            REQUIRE(score.resume.progress.frame == 2);
            REQUIRE(score.resume.progress.marker == 9);
            REQUIRE(score.resume.progress.loopOrdinal == 1);
            REQUIRE(score.resume.progress.valueCount == 3);
            REQUIRE(score.resume.progress.values[1].value == 0.25F);
            REQUIRE(score.resume.progress.values[2].value == 0.125F);
            ++score.context.migration->source.definitionRevision;
            REQUIRE(score.Restore() == Status::IncompatibleRevision);
            score.context.migration.reset();
            REQUIRE(score.Restore() == Status::IncompatibleRevision);
            REQUIRE(score.resume.progress.frame == 2);
        }

        TEST_CASE("Changed media cannot reuse a content frame without a matching marker", "[audio][music][checkpoint]") {
            Score score;
            score.media.marker.reset();
            score.Capture();
            score.Migrate();
            REQUIRE(score.Restore() == Status::MissingMarker);
            score.saved.policy = Policy::AllowSegmentRestart;
            REQUIRE(score.Restore() == Status::Restarted);
            REQUIRE_FALSE(score.resume.seekRequired);
            REQUIRE(score.resume.progress.frame == 0);
            REQUIRE(score.resume.progress.loopOrdinal == 0);
            REQUIRE(score.resume.progress.marker == 0);
        }

        TEST_CASE("Restart and content remaps cannot hide invalid progress from a known segment", "[audio][music][checkpoint]") {
            Score score;
            score.Capture(Policy::AllowSegmentRestart);
            REQUIRE(score.Restore() == Status::Restored);
            SECTION("missing marker would bypass loop overflow") {
                score.saved.loopOrdinal = std::numeric_limits<std::uint64_t>::max();
                score.context.media.marker.reset();
            }
            SECTION("a new content revision still shares the authored source definition") {
                const auto original = score.saved.binding;
                SECTION("frame at the exclusive end") {
                    score.saved.frame = 3;
                }
                SECTION("unknown source state") {
                    score.saved.binding.state = Stable<AdaptiveMusicStateId>(99);
                }
                auto destination = original;
                destination.contentRevision = ++score.context.media.contentRevision;
                score.context.media.marker->frame = 2;
                score.context.migration = AdaptiveMusicMigration{score.saved.binding, destination};
            }
            REQUIRE(score.Restore() == Status::InvalidPosition);
            CHECK(score.resume.progress.frame == 1);
            CHECK(score.resume.progress.loopOrdinal == 1);
            CHECK(score.resume.progress.binding.contentRevision == 10);
            CHECK(score.resume.seekRequired);
        }

        TEST_CASE("Score replacement cannot erase progress impossible in any former segment", "[audio][music][checkpoint]") {
            Score score;
            score.Capture(Policy::AllowSegmentRestart);
            REQUIRE(score.Restore() == Status::Restored);
            score.Migrate();
            SECTION("A new marker cannot replace the greatest possible exclusive end") {
                score.saved.frame = std::numeric_limits<std::uint32_t>::max();
            }
            SECTION("Restart cannot hide overflow even for the shortest possible source loop") {
                score.saved.loopOrdinal = std::numeric_limits<std::uint64_t>::max() / 2 + 1;
                score.context.media.marker.reset();
            }
            REQUIRE(score.Restore() == Status::InvalidPosition);
            CHECK(score.resume.progress.frame == 1);
            CHECK(score.resume.progress.binding.definitionRevision == 12);
            CHECK(score.resume.seekRequired);
        }

        TEST_CASE("Score replacement permits a shorter loop at the last valid source cursor", "[audio][music][checkpoint]") {
            Score score;
            auto &stem = score.definition.segments.front().stems.front();
            stem.end = stem.begin + 2;
            score.Capture(Policy::Exact, std::numeric_limits<std::uint64_t>::max());
            score.Migrate();
            stem.end = stem.begin + 1;
            score.context.media.marker->frame = 0;
            REQUIRE(score.Restore() == Status::Migrated);
            CHECK(score.resume.progress.loopOrdinal == score.saved.loopOrdinal);
            CHECK(score.resume.progress.frame == 0);
        }

        TEST_CASE("Content migration validates the last representable loop on both sides of a marker", "[audio][music][checkpoint]") {
            Score score;
            score.media.marker->frame = 0;
            score.Capture(Policy::AllowSegmentRestart, std::numeric_limits<std::uint64_t>::max());
            auto destination = score.saved.binding;
            destination.contentRevision = ++score.context.media.contentRevision;
            score.context.migration = AdaptiveMusicMigration{score.saved.binding, destination};
            score.context.media.marker->frame = 0;
            REQUIRE(score.Restore() == Status::Migrated);
            CHECK_FALSE(score.resume.seekRequired);
            CHECK(score.resume.progress.loopOrdinal == score.saved.loopOrdinal);
            score.context.media.marker->frame = 1;
            REQUIRE(score.Restore() == Status::InvalidPosition);
            CHECK(score.resume.progress.frame == 0);
        }

        TEST_CASE("Checkpoint fallback is explicit and malformed progress cannot replace a valid plan", "[audio][music][checkpoint]") {
            Score score;
            score.Capture();
            score.context.exactSeekAvailable = false;
            REQUIRE(score.Restore() == Status::SeekUnsupported);
            score.Capture(Policy::AllowSegmentRestart);
            REQUIRE(score.Restore() == Status::Restarted);
            REQUIRE_FALSE(score.resume.seekRequired);
            score.context.exactSeekAvailable = true;
            REQUIRE(score.Restore() == Status::Restored);
            auto expected = Status::InvalidCheckpoint;
            SECTION("foreign definition") {
                score.saved.definition = Asset<AdaptiveMusicDefinitionId>(11);
            }
            SECTION("oversized value count") {
                score.saved.valueCount = MaximumAdaptiveMusicParameters + 1;
            }
            SECTION("duplicate parameter") {
                score.saved.values[1] = score.saved.values[0];
                expected = Status::InvalidParameters;
            }
            SECTION("nonfinite control") {
                score.saved.values[0].value = std::numeric_limits<float>::quiet_NaN();
                expected = Status::InvalidParameters;
            }
            SECTION("stale definition timeline") {
                ++score.context.timeline.definitionRevision;
                expected = Status::InvalidTimeline;
            }
            SECTION("frame at exclusive end") {
                score.saved.frame = 3;
                expected = Status::InvalidPosition;
            }
            SECTION("loop position overflows") {
                score.saved.loopOrdinal = std::numeric_limits<std::uint64_t>::max();
                expected = Status::InvalidPosition;
            }
            REQUIRE(score.Restore() == expected);
            REQUIRE(score.resume.progress.frame == 1);
            REQUIRE(score.resume.seekRequired);
        }
    }  // namespace
}  // namespace Horo::Audio
