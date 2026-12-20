#include "AudioVoicePlaybackTestFixture.h"
#include "Horo/Editor/AudioClipDocument.h"

#include <limits>

namespace Horo::Editor {
    namespace {
        using namespace Audio;
        const auto Instance = DocumentInstanceId::Create(617).Value();

        std::unique_ptr<AudioClipDocument> Clip(const std::uint64_t frames = 512) {
            DocumentIdentity identity{{DocumentKind::Asset, SourceDocumentId::Parse("audio/drums.clip").Value()}, Instance};
            AudioClipAssetSchema schema;
            schema.payload.media = {{48'000, MakeAudioSpeakerLayout(AudioSpeakerPreset::Mono)}, frames};
            schema.annotations.loudness = AudioLoudnessMetadata{.integratedLufs = -16.0F};
            auto document = AudioClipDocument::Open(identity, 7, schema);
            REQUIRE(document.HasValue());
            return std::move(document).Value();
        }

        TEST_CASE("Clip preview markers and loops drive resident voice controls at half-open source boundaries",
                  "[audio][authoring][clip]") {
            auto document = Clip();
            const AudioLoopRegion loop{{1}, 3, 7};
            const AudioMarker marker{{1}, 5, "attack"};
            REQUIRE(document->Apply(Instance, 7, ClipRowEdit<AudioLoopRegion>{0, {}, loop}).HasValue());
            REQUIRE(document->Apply(Instance, 8, ClipRowEdit<AudioMarker>{0, {}, marker}).HasValue());
            auto registry = PlaybackTest::Registry();
            PlaybackTest::Samples samples;
            auto voice = PlaybackTest::Playback(registry, samples);
            const auto repeat = document->Preview(Instance, 9, voice.Voice(), ClipPreviewAction::RepeatLoop, loop.id);
            const auto seek = document->Preview(Instance, 9, voice.Voice(), ClipPreviewAction::SeekMarker, marker.id);
            REQUIRE(repeat);
            REQUIRE(seek);
            REQUIRE(voice.Apply(*repeat) == nullptr);
            REQUIRE(voice.Apply(*seek) == nullptr);
            CHECK(voice.Cursor().frame == 5);
            PlaybackTest::Control(voice, AudioVoiceControl::Start);
            REQUIRE(voice.Render(samples.Destination(2)).error == nullptr);
            CHECK(voice.Cursor().frame == 3);
            REQUIRE(voice.Render(samples.Destination(4)).error == nullptr);
            CHECK(voice.Cursor().frame == 3);
            REQUIRE(document->Undo(Instance, 9).HasValue());
            CHECK_FALSE(document->Preview(Instance, 9, voice.Voice(), ClipPreviewAction::RepeatLoop, loop.id));
            CHECK_FALSE(document->Preview(Instance, 10, voice.Voice(), ClipPreviewAction::SeekMarker, marker.id));
            REQUIRE(document->Redo(Instance, 10).HasValue());
            CHECK(document->Source().annotations.markers.front() == marker);
            CHECK(document->Source().annotations.loudness->integratedLufs == -16.0F);
        }

        TEST_CASE("Waveform scrubbing seeks unmarked resident frames without editing history", "[audio][authoring][clip]") {
            auto document = Clip();
            const AudioMarker marker{{1}, 42, "cue"};
            REQUIRE(document->Apply(Instance, 7, ClipRowEdit<AudioMarker>{0, {}, marker}).HasValue());
            REQUIRE(document->Undo(Instance, 8).HasValue());
            auto registry = PlaybackTest::Registry();
            PlaybackTest::Samples samples;
            auto voice = PlaybackTest::Playback(registry, samples);
            for (const auto frame : {127U, 0U, 511U}) {
                const auto request = document->Scrub(Instance, 9, voice.Voice(), frame);
                REQUIRE(request);
                REQUIRE(voice.Apply(*request) == nullptr);
                CHECK(voice.Cursor().frame == frame);
            }
            CHECK_FALSE(document->Scrub(Instance, 9, voice.Voice(), 512));
            CHECK_FALSE(document->Scrub(Instance, 8, voice.Voice(), 0));
            CHECK_FALSE(document->Scrub({}, 9, voice.Voice(), 0));
            CHECK_FALSE(document->Scrub(Instance, 9, {}, 0));
            CHECK(document->Revision() == 9);
            CHECK(document->Source().annotations.markers.empty());
            REQUIRE(document->Redo(Instance, 9).HasValue());
            CHECK(document->Source().annotations.markers.front() == marker);
        }

        TEST_CASE("Clip edits preserve ordered markers and undo history on invalid ranges or stale rows", "[audio][authoring][clip]") {
            auto document = Clip();
            const AudioMarker a{{1}, 0, "start"};
            const AudioMarker b{{2}, 511, "last"};
            const AudioMarker moved{{2}, 8, "move"};
            using Marker = ClipRowEdit<AudioMarker>;
            REQUIRE(document->Apply(Instance, 7, Marker{0, {}, b}).HasValue());
            REQUIRE(document->Apply(Instance, 8, Marker{0, {}, a}).HasValue());
            REQUIRE(document->Apply(Instance, 9, Marker{1, b, moved}).HasValue());
            REQUIRE(document->Undo(Instance, 10).HasValue());
            CHECK(document->Apply(Instance, 11, Marker{0, b, moved}).HasError());
            CHECK(document->Apply(Instance, 11, Marker{1, b, a}).HasError());
            CHECK(document->Apply(Instance, 11, Marker{2, {}, a}).HasError());
            CHECK(document->Apply(Instance, 11, Marker{1, b, AudioMarker{{2}, 512, "end"}}).HasError());
            CHECK(document->Apply(Instance, 11, Marker{1, b, AudioMarker{{2}, 2, std::string(MaximumAudioMarkerLabelBytes + 1, 'x')}})
                      .HasError());
            CHECK(document->Apply(Instance, 11, ClipRowEdit<AudioLoopRegion>{0, {}, AudioLoopRegion{{3}, 511, 513}}).HasError());
            CHECK(document->Apply(Instance, 10, Marker{1, b, moved}).HasError());
            CHECK(document->Apply({}, 11, Marker{1, b, moved}).HasError());
            CHECK(document->Revision() == 11);
            REQUIRE(document->Redo(Instance, 11).HasValue());
            CHECK(document->Source().annotations.markers == std::vector<AudioMarker>{a, moved});
            REQUIRE(document->Apply(Instance, 12, Marker{0, a, {}}).HasValue());
            CHECK(document->Source().annotations.markers == std::vector<AudioMarker>{moved});
            REQUIRE(document->Undo(Instance, 13).HasValue());
            CHECK(document->Source().annotations.markers == std::vector<AudioMarker>{a, moved});
        }

        TEST_CASE("Clip inspection never truncates wide annotation frames into playback commands", "[audio][authoring][clip]") {
            constexpr std::uint64_t Wide = 1ULL << 32;
            auto document = Clip(Wide + 10);
            const AudioVoiceHandle voice{PlaybackTest::Owner(), 1, 1};
            REQUIRE(document->Scrub(Instance, 7, voice, Wide - 1));
            CHECK_FALSE(document->Scrub(Instance, 7, voice, Wide));
            const AudioMarker marker{{1}, Wide + 1, "wide"};
            const AudioLoopRegion loop{{2}, 3, Wide + 7};
            REQUIRE(document->Apply(Instance, 7, ClipRowEdit<AudioMarker>{0, {}, marker}).HasValue());
            REQUIRE(document->Apply(Instance, 8, ClipRowEdit<AudioLoopRegion>{0, {}, loop}).HasValue());
            CHECK_FALSE(document->Preview(Instance, 9, voice, ClipPreviewAction::SeekMarker, marker.id));
            CHECK_FALSE(document->Preview(Instance, 9, voice, ClipPreviewAction::RepeatLoop, loop.id));
        }

        TEST_CASE("Clip waveform queries respect zoom, exclusive edges and the final short window", "[audio][authoring][clip]") {
            AudioAnalysisMetadata analysis;
            analysis.waveformLevels = {{2, {{0, 2, -1, 0}, {2, 2, 0, 1}, {4, 1, 0.25F, 0.25F}}},
                                       {4, {{0, 4, -1, 1}, {4, 1, 0.25F, 0.25F}}},
                                       {8, {{0, 5, -1, 1}}}};
            const auto zoom = ClipWaveform(analysis, 2, 4, 1);
            REQUIRE(zoom.size() == 1);
            CHECK(zoom.front().firstFrame == 2);
            const auto full = ClipWaveform(analysis, 0, 5, 2);
            REQUIRE(full.size() == 2);
            CHECK(full.front().frameCount == 4);
            CHECK(full.back().frameCount == 1);
            CHECK(ClipWaveform(analysis, 0, 5, 1).front().frameCount == 5);
            CHECK(ClipWaveform(analysis, 1, 2, 0).empty());
            CHECK(ClipWaveform(analysis, 2, 2, 1).empty());
            CHECK(ClipWaveform(analysis, 4, 6, 1).empty());
            CHECK(ClipWaveform(analysis, 0, std::numeric_limits<std::uint64_t>::max(), 8).empty());
        }
    }  // namespace
}  // namespace Horo::Editor
