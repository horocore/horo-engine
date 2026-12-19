#include "Horo/Audio/AudioSaveAdapter.h"

#include <catch2/catch_test_macros.hpp>
#include <vector>

namespace Horo::Audio {
    namespace {
        using namespace Runtime;

        Assets::AssetId Asset(std::uint8_t marker) {
            return Assets::AssetId::FromBytes({marker});
        }

        AudioSaveSnapshot World() {
            AudioSaveSnapshot saved{{12}, 3, 5, {}};
            auto &state = saved.state;
            auto &music = state.music.emplace();
            music.definition = AdaptiveMusicDefinitionId::Create(Asset(1)).Value();
            music.binding = {9, AdaptiveMusicStateId::Create(2).Value(), AdaptiveMusicSegmentId::Create(3).Value(), 7};
            music.loopOrdinal = 11;
            music.frame = 2400;
            music.marker = 37;
            music.policy = AdaptiveMusicResumePolicy::AllowSegmentRestart;
            music.valueCount = 1;
            music.values[0] = {AudioParameterId::Create(6).Value(), 0.75F};
            state.dialogue = SavedDialogueCue{AudioEventId::Create(7).Value(), 2};
            state.ambienceCount = 2;
            state.ambience[0] = {AudioAmbienceId::Create(4).Value(), AudioSoundId::Create(Asset(2)).Value(), 13};
            state.ambience[1] = {AudioAmbienceId::Create(5).Value(), AudioSoundId::Create(Asset(3)).Value(), 14};
            state.snapshotCount = 1;
            state.snapshots[0] = {Asset(4), Asset(5), 7, -3};
            return saved;
        }

        Result<RuntimeSaveSnapshot> Capture(const AudioSaveSnapshot &saved, RuntimeSaveCaptureLimits limits = {}) {
            const auto binding =
                BindAudioSaveCapture(SaveParticipantId::Parse("horo.audio.scene").Value(), SaveRecordId::FromBytes({4}).Value(), [&] {
                return Result<AudioSaveSnapshot>::Success(saved);
            });
            REQUIRE(binding.HasValue());
            CHECK_FALSE(binding.Value().descriptor.required);
            CanonicalStateParticipantRegistry registry;
            REQUIRE(registry.Register(binding.Value().descriptor, binding.Value().adapter).HasValue());
            const auto participants = registry.Snapshot();
            REQUIRE(participants.HasValue());
            const RuntimeSaveCaptureProvenance provenance{CapturedStateId::FromBytes({3}).Value(),
                                                          {12},
                                                          3,
                                                          5,
                                                          participants.Value().Generation()};
            auto prepared = RuntimeSaveCaptureBuilder::Create(provenance, participants.Value(), limits);
            REQUIRE(prepared.HasValue());
            auto builder = std::move(prepared).Value();
            if (const auto captured = builder.CaptureParticipants(); captured.HasError())
                return Result<RuntimeSaveSnapshot>::Failure(captured.ErrorValue());
            return builder.Seal();
        }

        std::vector<std::byte> Record(const AudioSaveSnapshot &saved) {
            const auto snapshot = Capture(saved);
            REQUIRE(snapshot.HasValue());
            REQUIRE(snapshot.Value().Records().size() == 1);
            const auto &record = snapshot.Value().Records().front();
            REQUIRE(record.SegmentCount() == 1);
            auto bytes = record.Segment(0);
            return {bytes.begin(), bytes.end()};
        }

        TEST_CASE("Audio save records retain counted semantic state without transient storage", "[audio][save][capture]") {
            auto original = World();
            const auto bytes = Record(original);
            original.state.music->values.back() = {AudioParameterId::Create(31).Value(), 9.0F};
            original.state.ambience.back() = original.state.ambience.front();
            original.state.snapshots.back() = original.state.snapshots.front();
            CHECK(Record(original) == bytes);
            const auto decoded = DecodeAudioSaveRecord(bytes);
            REQUIRE(decoded.HasValue());
            const auto &restored = decoded.Value();
            REQUIRE(restored.music);
            CHECK(restored.music->binding == original.state.music->binding);
            CHECK(restored.music->policy == AdaptiveMusicResumePolicy::AllowSegmentRestart);
            CHECK(restored.music->frame == 2400);
            CHECK(restored.music->marker == 37);
            CHECK(restored.music->values[0].value == 0.75F);
            CHECK(restored.dialogue == original.state.dialogue);
            CHECK(restored.ambience[1] == original.state.ambience[1]);
            CHECK(restored.snapshots[0] == original.state.snapshots[0]);
            CHECK(Record({{12}, 3, 5, restored}) == bytes);
            CHECK(DecodeAudioSaveRecord(Record({{12}, 3, 5, {}})).HasValue());
        }

        TEST_CASE("A full audio checkpoint fits one bounded participant record", "[audio][save]") {
            auto saved = World();
            auto &state = saved.state;
            auto &music = *state.music;
            for (std::uint32_t i = 0; i < music.values.size(); ++i)
                music.values[i] = {AudioParameterId::Create(i + 1).Value(), 0.5F};
            music.valueCount = static_cast<std::uint32_t>(music.values.size());
            for (std::uint32_t i = 0; i < state.ambience.size(); ++i)
                state.ambience[i] = {AudioAmbienceId::Create(i + 1).Value(), AudioSoundId::Create(Asset(3)).Value(), 14};
            state.ambienceCount = static_cast<std::uint32_t>(state.ambience.size());
            for (std::uint8_t i = 0; i < state.snapshots.size(); ++i)
                state.snapshots[i] = {Asset(static_cast<std::uint8_t>(i + 1)), Asset(5), 7, -3};
            state.snapshotCount = static_cast<std::uint32_t>(state.snapshots.size());
            const auto bytes = Record(saved);
            const auto decoded = DecodeAudioSaveRecord(bytes);
            REQUIRE(decoded.HasValue());
            CHECK(decoded.Value().ambience == state.ambience);
            CHECK(decoded.Value().snapshots == state.snapshots);
            REQUIRE(decoded.Value().music);
            CHECK(decoded.Value().music->valueCount == music.valueCount);
            CHECK(Record({{12}, 3, 5, decoded.Value()}) == bytes);
        }

        TEST_CASE("Audio capture rejects mismatched world barriers, invalid counts and insufficient copy capacity", "[audio][save]") {
            auto saved = World();
            RuntimeSaveCaptureLimits limits;
            SECTION("wrong tick") {
                ++saved.epoch.value;
            }
            SECTION("wrong world") {
                ++saved.sceneIncarnation;
            }
            SECTION("wrong revision") {
                ++saved.sceneRevision;
            }
            SECTION("oversized ambience prefix") {
                saved.state.ambienceCount = MaximumSavedAmbiences + 1;
            }
            SECTION("duplicate emitter") {
                saved.state.ambience[1].emitter = saved.state.ambience[0].emitter;
            }
            SECTION("copy budget") {
                limits.maximumCopiedRecordBytes = 16;
            }
            CHECK(Capture(saved, limits).HasError());
        }

        TEST_CASE("Audio save decoder rejects every truncation, trailing bytes and unsupported versions", "[audio][save]") {
            auto bytes = Record(World());
            for (std::size_t length = 0; length < bytes.size(); ++length)
                REQUIRE(DecodeAudioSaveRecord(std::span{bytes}.first(length)).HasError());
            bytes.push_back(std::byte{1});
            CHECK(DecodeAudioSaveRecord(bytes).HasError());
            bytes.pop_back();
            bytes.front() = std::byte{2};
            CHECK(DecodeAudioSaveRecord(bytes).HasError());
        }

        class PartialContent final : public IAudioSaveContent {
        public:
            bool Available(const SavedAudioAmbience &item) const noexcept override {
                return item.contentRevision == 14;
            }

            bool Available(const SavedMixerSnapshot &) const noexcept override {
                return true;
            }

            bool Available(const SavedDialogueCue &) const noexcept override {
                return false;
            }

            bool Available(const AdaptiveMusicCheckpoint &) const noexcept override {
                return false;
            }
        };

        TEST_CASE("Headless audio load preserves logical progress until content and output are available", "[audio][save][restore]") {
            const auto decoded = DecodeAudioSaveRecord(Record(World()));
            REQUIRE(decoded.HasValue());
            const auto &logical = decoded.Value();
            const auto deferred = PrepareAudioPlayback(logical, AudioRestoreOutput::Deferred, MissingAudioPolicy::Reject, nullptr);
            REQUIRE(deferred.HasValue());
            CHECK_FALSE(deferred.Value().playback);
            PartialContent content;
            CHECK(PrepareAudioPlayback(logical, AudioRestoreOutput::Available, MissingAudioPolicy::Reject, &content).HasError());
            const auto plan = PrepareAudioPlayback(logical, AudioRestoreOutput::Available, MissingAudioPolicy::SkipUnavailable, &content);
            REQUIRE(plan.HasValue());
            REQUIRE(plan.Value().playback);
            CHECK(plan.Value().skipped == 3);
            const auto &available = *plan.Value().playback;
            CHECK_FALSE(available.music);
            CHECK_FALSE(available.dialogue);
            REQUIRE(available.ambienceCount == 1);
            CHECK(available.ambience[0] == logical.ambience[1]);
            CHECK(available.snapshots[0] == logical.snapshots[0]);
            AudioRestoreSession session;
            REQUIRE(session.Prepare(available) == AudioRestoreStatus::Prepared);
            CHECK(session.Check({}) == AudioRestoreStatus::Waiting);
            CHECK(logical.music.has_value());
            CHECK(logical.dialogue.has_value());
            CHECK(logical.ambienceCount == 2);
        }
    }  // namespace
}  // namespace Horo::Audio
