#include "AudioFrontendTestFixture.h"
#include "Horo/Audio/AudioSaveState.h"

#include <type_traits>

namespace Horo::Tests::VoiceRenderFixture {
    namespace {
        using Status = AudioRestoreStatus;

        /** @brief Stable archive identities independent of registry slots and device selection. */
        Assets::AssetId SavedAsset(const std::uint8_t marker) {
            std::array<std::uint8_t, 16> bytes{};
            bytes.back() = marker;
            return Assets::AssetId::FromBytes(bytes);
        }

        /** @brief Two active presets in application order, one looping emitter and an optional narrative restart. */
        AudioSaveState SavedWorld() {
            AudioSaveState state;
            state.ambienceCount = 1;
            state.ambience[0] = {IdOf<AudioAmbienceId>(8), AudioSoundId::Create(SavedAsset(1)).Value(), 9};
            state.snapshotCount = 2;
            state.snapshots[0] = {SavedAsset(2), SavedAsset(3), 4, 0};
            state.snapshots[1] = {SavedAsset(4), SavedAsset(3), 5, 1};
            state.dialogue = SavedDialogueCue{IdOf<AudioEventId>(10), 2};
            return state;
        }

        TEST_CASE("Audio save accepts only versioned semantic identities within participant bounds", "[audio][save]") {
            STATIC_REQUIRE(std::is_trivially_copyable_v<AudioSaveState>);
            STATIC_REQUIRE_FALSE(std::is_convertible_v<AudioVoiceHandle, AudioAmbienceId>);
            AudioRestoreSession session;
            auto state = SavedWorld();
            REQUIRE(ValidateAudioSaveState(state) == Status::Ready);
            SECTION("version") {
                ++state.version;
                CHECK(session.Prepare(state) == Status::UnsupportedVersion);
            }
            SECTION("emitter capacity") {
                state.ambienceCount = MaximumSavedAmbiences + 1;
                CHECK(session.Prepare(state) == Status::Capacity);
            }
            SECTION("preset capacity") {
                state.snapshotCount = MaximumSavedMixerSnapshots + 1;
                CHECK(session.Prepare(state) == Status::Capacity);
            }
            SECTION("duplicate emitter") {
                state.ambience[1] = state.ambience[0];
                ++state.ambienceCount;
                CHECK(session.Prepare(state) == Status::Invalid);
            }
            SECTION("duplicate preset") {
                state.snapshots[1].preset = state.snapshots[0].preset;
                CHECK(session.Prepare(state) == Status::Invalid);
            }
            SECTION("missing cue revision") {
                state.dialogue->revision = 0;
                CHECK(session.Prepare(state) == Status::Invalid);
            }
            SECTION("transient or invalid sound") {
                state.ambience[0].sound = {};
                CHECK(session.Prepare(state) == Status::Invalid);
            }
            CHECK(session.Check({}) == Status::Waiting);
            CHECK_FALSE(session.Dialogue());
            REQUIRE(session.Prepare({}) == Status::Prepared);
            CHECK(session.Check({}) == Status::Ready);
            CHECK_FALSE(session.Dialogue());
        }

        TEST_CASE("Music migration and snapshot acknowledgement gate the semantic audio restore", "[audio][save]") {
            auto state = SavedWorld();
            const auto entry = IdOf<AdaptiveMusicStateId>(3);
            const auto segment = IdOf<AdaptiveMusicSegmentId>(7);
            const auto stem = IdOf<AdaptiveMusicStemId>(6);
            const auto clip = AudioClipId::Create(SavedAsset(9)).Value();
            AdaptiveMusicDefinition definition{AdaptiveMusicDefinitionId::Create(SavedAsset(8)).Value(),
                                               2,
                                               entry,
                                               {{entry, segment}},
                                               {{segment, {{stem, clip, 0, 100}}}}};
            AdaptiveMusicMedia media{segment, 10, AdaptiveMusicMarker{9, 20}};
            REQUIRE(CaptureAdaptiveMusic(definition, entry, media, 120, {}, AdaptiveMusicResumePolicy::Exact, state.music.emplace()) ==
                    AdaptiveMusicCheckpointStatus::Captured);
            AudioRestoreSession session;
            REQUIRE(session.Prepare(state) == Status::Waiting);
            ++definition.revision;
            ++media.contentRevision;
            media.marker->frame = 40;
            AudioMusicTimeline timeline{{Owner, 3, 5}, definition.revision, Scope, 1, 2, 48'000};
            AudioRestoreMusic current{definition, {timeline, media, true, {}}};
            CHECK(session.Prepare(state, &current) == Status::MusicRejected);
            CHECK_FALSE(session.Music());
            const AdaptiveMusicBinding destination{definition.revision, entry, segment, media.contentRevision};
            current.context.migration = AdaptiveMusicMigration{state.music->binding, destination};
            REQUIRE(session.Prepare(state, &current) == Status::Prepared);
            REQUIRE(session.Music());
            CHECK(session.Music()->seekRequired);
            CHECK(session.Music()->progress.frame == 40);
            const auto cue = state.dialogue;
            state.dialogue.reset();
            state.music.reset();
            CHECK(session.Dialogue() == cue);
            AudioRestoreReadiness evidence{std::span{state.snapshots}.first(2), {}, {{Owner, 1, 1}, 1, 3}};
            CHECK(session.Check(evidence) == Status::Waiting);
            evidence.positioned = AudioPositionedMusic{timeline, destination, 1, 20};
            CHECK(session.Check(evidence) == Status::Incompatible);
            evidence.positioned->frame = 40;
            ++evidence.positioned->timeline.transport.generation;
            CHECK(session.Check(evidence) == Status::Incompatible);
            evidence.positioned->timeline = timeline;
            evidence.device.device.owner = IdOf<AudioRuntimeId>(99);
            CHECK(session.Check(evidence) == Status::Incompatible);
            evidence.device.device.owner = Owner;
            ++evidence.device.callbackEpoch;
            CHECK(session.Check(evidence) == Status::Incompatible);
            evidence.device.callbackEpoch = timeline.scope.epoch;
            CHECK(session.Check(evidence) == Status::Ready);
            std::swap(state.snapshots[0], state.snapshots[1]);
            CHECK(session.Check(evidence) == Status::Incompatible);
            CHECK(session.Prepare(state) == Status::Duplicate);
        }

        TEST_CASE("Only compatible ready ambience reaches the real frontend and consumes one applied receipt", "[audio][save]") {
            PreviewRig rig;
            auto state = SavedWorld();
            AudioRestoreSession session;
            REQUIRE(session.Prepare(state) == Status::Prepared);
            const auto live = rig.frontend->Snapshot();
            AudioAmbienceBinding binding{state.ambience[0], rig.registry->Snapshot(live.voice).Value()};
            AudioRestoreReadiness evidence{std::span{state.snapshots}.first(2), {}, live.device};
            const auto start = [&] {
                return session.SubmitAmbience(*rig.frontend, binding, evidence);
            };
            CHECK(start().status == Status::Waiting);
            rig.Activate();
            evidence.applied = evidence.applied.first(1);
            CHECK(start().status == Status::Waiting);
            evidence.applied = std::span{state.snapshots}.first(2);
            ++state.snapshots[1].revision;
            CHECK(start().status == Status::Incompatible);
            --state.snapshots[1].revision;
            ++binding.resolved.contentRevision;
            CHECK(start().status == Status::Incompatible);
            --binding.resolved.contentRevision;
            ++evidence.device.formatRevision;
            CHECK(start().status == Status::Incompatible);
            evidence.device = live.device;
            ++binding.voice.voice.generation;
            CHECK(start().status == Status::Incompatible);
            binding.voice.state = AudioVoiceState::Created;
            binding.voice.voice = live.voice;
            CHECK(start().status == Status::Waiting);
            CHECK(rig.frontend->Snapshot().pendingOperations == 0);

            binding.voice = rig.registry->Snapshot(live.voice).Value();
            const auto accepted = start();
            REQUIRE(accepted.status == Status::Submitted);
            REQUIRE(accepted.admission.status == AudioCommandStagingStatus::Ok);
            ++evidence.device.callbackEpoch;
            CHECK(start().status == Status::Incompatible);
            evidence.device = live.device;
            CHECK(start().status == Status::Duplicate);
            CHECK(rig.frontend->Snapshot().pendingOperations == 1);
            REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
            REQUIRE(rig.output->null->AdvanceCallback().HasValue());
            std::array<AudioFrontendOperationResult, 2> receipts;
            REQUIRE(rig.frontend->DrainTransportResults(receipts) == 1);
            CHECK(receipts[0].acceptedSequence == accepted.admission.sequence);
            CHECK(receipts[0].disposition == AudioFrontendOperationDisposition::Applied);
            CHECK(receipts[0].owner == live.owner);
            CHECK(rig.output->left[8] > 0.0F);
            CHECK(start().status == Status::Duplicate);
            CHECK(rig.frontend->Snapshot().pendingOperations == 0);
        }
    }  // namespace
}  // namespace Horo::Tests::VoiceRenderFixture
