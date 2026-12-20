#include "AudioFrontendTestFixture.h"
#include "Horo/Editor/MixerPanelSession.h"

namespace Horo::Tests::VoiceRenderFixture {
    namespace {
        Editor::MixerAssetDocument MixerDocument(const std::uint64_t instance, const MixerAssetSchema &asset) {
            Editor::DocumentIdentity id{{Editor::DocumentKind::Asset, Editor::SourceDocumentId::Parse("audio/editor.mixer").Value()},
                                        Editor::DocumentInstanceId::Create(instance).Value()};
            auto document = Editor::MixerAssetDocument::Open(id, asset);
            REQUIRE(document.HasValue());
            return std::move(document).Value();
        }

        TEST_CASE("Mixer panel auditions sends to a return without admitting direct return voices", "[audio][editor][mixer]") {
            auto asset = Asset();
            const auto dry = asset.buses[1].id;
            const auto wet = asset.buses[2].id;
            const auto other = asset.buses[3].id;
            asset.buses[2].role = MixerBusRole::Return;
            asset.routes.push_back({IdOf<AudioRouteId>(80), dry, wet, MixerRouteKind::Send, MixerSendTap::PostFader, -6.0206F});
            auto document = MixerDocument(1, asset);
            const auto source = document.Snapshot().Value();
            Editor::MixerPanelSession panel(source);

            REQUIRE(panel.Select(source, {wet, std::nullopt, true}));
            CHECK_FALSE(panel.Audition(source, wet));
            CHECK(panel.Audition(source, dry));
            CHECK(panel.Audition(source, other));

            REQUIRE(panel.Select(source, {wet, wet, true}));
            REQUIRE(panel.Selection(source));
            CHECK(panel.Selection(source)->metersVisible);
            CHECK(panel.Selection(source)->selected == wet);
            CHECK_FALSE(panel.Audition(source, wet));
            CHECK(panel.Audition(source, dry));
            CHECK_FALSE(panel.Audition(source, other));
            CHECK_FALSE(document.IsDirty());
        }

        TEST_CASE("Delayed mixer selections cannot roll back the audition revision", "[audio][editor][mixer]") {
            auto document = MixerDocument(1, Asset());
            const auto original = document.Snapshot().Value();
            const auto &music = original.Asset().buses[1];
            const auto effects = original.Asset().buses[2].id;
            const std::array<Editor::MixerDocumentCommand, 1> change{
                Editor::EditMixerBus{music.id, music.displayName, music.layout, {.gainDb = -3.0F}}};
            REQUIRE(document.Execute(original.Revision(), change).HasValue());
            const auto current = document.Snapshot().Value();
            Editor::MixerPanelSession reopened(current);
            CHECK_FALSE(reopened.Select(original, {effects, effects, false}));

            Editor::MixerPanelSession panel(original);
            REQUIRE(panel.Select(current, {music.id, music.id, true}));
            CHECK_FALSE(panel.Select(original, {effects, effects, false}));
            CHECK_FALSE(panel.Selection(original));
            REQUIRE(panel.Selection(current));
            CHECK(panel.Selection(current)->metersVisible);
            CHECK(panel.Audition(current, music.id));
            CHECK_FALSE(panel.Audition(current, effects));
            CHECK(panel.Select(current, {effects, effects, false}));
        }

        TEST_CASE("Mixer panel never displays a hidden, foreign or stale meter", "[audio][editor][mixer][meter]") {
            auto document = MixerDocument(1, Asset());
            const auto source = document.Snapshot().Value();
            const auto music = source.Asset().buses[1].id;
            const auto effects = source.Asset().buses[2].id;
            Editor::MixerPanelSession panel(source);
            const MixerMeterTap tap{music, MixerSendTap::PostFader};
            PreviewRig rig(16, AudioLatencyProfile::Balanced, 1, AudioBackendKind::NullAudio, tap);
            rig.Activate();
            rig.Control(AudioVoiceControl::Start);
            REQUIRE(rig.frontend->Pump({1, 1'000'000'000}).HasValue());
            bool rendered = true;
            for (unsigned block = 1; block < 300; ++block)
                rendered &= rig.output->null->AdvanceCallback().HasValue();
            REQUIRE(rendered);
            MixerMeterReading reading;
            reading.endFrame = 42;
            REQUIRE(panel.Select(source, {music, std::nullopt, false}));
            CHECK_FALSE(panel.ReadMeter(source, *rig.frontend, Identity(1), reading));
            REQUIRE(panel.Select(source, {effects, std::nullopt, true}));
            CHECK_FALSE(panel.ReadMeter(source, *rig.frontend, Identity(1), reading));
            REQUIRE(panel.Select(source, {music, std::nullopt, true}));
            const auto foreign = MixerDocument(2, Asset()).Snapshot().Value();
            CHECK_FALSE(panel.ReadMeter(foreign, *rig.frontend, Identity(1), reading));
            auto stale = Identity(1);
            ++stale.assetRevision;
            CHECK_FALSE(panel.ReadMeter(source, *rig.frontend, stale, reading));
            CHECK(reading.endFrame == 42);
            REQUIRE(panel.ReadMeter(source, *rig.frontend, Identity(1), reading));
            CHECK(reading.endFrame == 4800);
            CHECK(reading.tap == tap);
            CHECK(reading.samplePeak > 0);
            CHECK_FALSE(document.IsDirty());
            rig.frontend->Close();
            CHECK_FALSE(panel.ReadMeter(source, *rig.frontend, Identity(1), reading));
        }

        TEST_CASE("Mixer panel auditions only upstream sources without editing authored mutes", "[audio][editor][mixer]") {
            auto asset = Asset();
            const auto group = asset.buses[1].id;
            const auto child = asset.buses[2].id;
            const auto other = asset.buses[3].id;
            asset.routes[1].destination = group;
            auto document = MixerDocument(1, asset);
            const auto source = document.Snapshot().Value();
            Editor::MixerPanelSession panel(source);
            REQUIRE(panel.Select(source, {child, group, true}));
            CHECK(panel.Audition(source, group));
            CHECK(panel.Audition(source, child));
            CHECK_FALSE(panel.Audition(source, other));
            CHECK_FALSE(panel.Select(source, {child, IdOf<AudioBusId>(99), false}));
            REQUIRE(panel.Selection(source));
            CHECK(panel.Selection(source)->metersVisible);
            CHECK(panel.Selection(source)->selected == child);
            const auto reopened = MixerDocument(2, asset).Snapshot().Value();
            CHECK_FALSE(panel.Audition(reopened, child));
            CHECK_FALSE(panel.Select(reopened, {child, child, true}));
            REQUIRE(panel.Select(source, {group, std::nullopt, false}));
            CHECK(panel.Audition(source, other));
            CHECK_FALSE(panel.Audition(source, IdOf<AudioBusId>(99)));
            CHECK_FALSE(document.IsDirty());
            CHECK(document.Snapshot().Value().Asset() == asset);
        }

        TEST_CASE("Mixer panel publishes the current gain revision and undo through the playing frontend", "[audio][editor][mixer]") {
            PreviewRig rig;
            rig.Activate();
            rig.Control(AudioVoiceControl::Start);
            const auto full = rig.output->left[8];
            auto &frontend = *rig.frontend;
            const auto pump = [&] {
                REQUIRE(frontend.Pump({1, 1'000'000'000}).HasValue());
            };
            pump();
            auto document = MixerDocument(1, Asset());
            const auto original = document.Snapshot().Value();
            Editor::MixerPanelSession panel(original);
            const auto &music = original.Asset().buses[1];
            // Solo a different bus in the editor. It must not be baked into the playback revision.
            REQUIRE(panel.Select(original, {music.id, original.Asset().buses[2].id, true}));
            CHECK_FALSE(panel.Audition(original, music.id));
            const std::array<Editor::MixerDocumentCommand, 1> change{
                Editor::EditMixerBus{music.id, music.displayName, music.layout, {.gainDb = -6.0206F}}};
            REQUIRE(document.Execute(original.Revision(), change).HasValue());
            CHECK_FALSE(panel.Selection(document.Snapshot().Value()));
            const auto profile = MixerFixture::Profile();
            CHECK(panel.Publish(document, frontend, Identity(1), profile, 1, 4).HasError());
            CHECK(panel.Publish(MixerDocument(2, Asset()), frontend, Identity(1), profile, 1, 4).HasError());
            const auto publish = [&](const std::uint64_t generation, const float target) {
                const auto admitted = panel.Publish(document, frontend, Identity(generation), profile, generation - 1, 4);
                REQUIRE(admitted.HasValue());
                REQUIRE(admitted.Value().status == AudioCommandStagingStatus::Ok);
                pump();
                REQUIRE(rig.output->null->AdvanceCallback().HasValue());
                pump();
                CHECK(frontend.Snapshot().mixerGeneration == generation);
                CHECK(std::abs(rig.output->left[8] - target) < 2e-6F);
            };
            const auto rejected = panel.Publish(document, frontend, Identity(2), profile, 99, 4);
            REQUIRE(rejected.HasValue());
            CHECK(rejected.Value().status == AudioCommandStagingStatus::InvalidCommand);
            REQUIRE(panel.Selection(original));
            const auto edited = document.Snapshot().Value();
            SECTION("An accepted revision expires older audition choices") {
                publish(2, 0.5F * full);
                CHECK_FALSE(panel.Selection(original));
                CHECK_FALSE(panel.Audition(original, original.Asset().buses[2].id));
                CHECK_FALSE(panel.Select(original, {music.id, music.id, true}));
                CHECK_FALSE(panel.Selection(edited));
            }
            SECTION("Publishing an already selected revision keeps its choices") {
                REQUIRE(panel.Select(edited, {music.id, music.id, true}));
                publish(2, 0.5F * full);
                CHECK(panel.Audition(edited, music.id));
            }
            REQUIRE(document.Undo(document.Revision()).HasValue());
            publish(3, full);
            CHECK_FALSE(panel.Select(edited, {music.id, music.id, true}));
            CHECK_FALSE(document.IsDirty());
        }
    }  // namespace
}  // namespace Horo::Tests::VoiceRenderFixture
