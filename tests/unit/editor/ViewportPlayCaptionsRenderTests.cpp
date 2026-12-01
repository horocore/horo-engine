#include "Horo/Editor/Localization/LocalizationService.h"
#include "Horo/Runtime/Ui/UiCaptionSettings.h"
#include "editor/screens/workspace/panels/viewport/ViewportPlayCaptions.h"
#include "editor_ui/HeadlessEditorGuiFixture.h"

#include <catch2/catch_test_macros.hpp>
#include <imgui.h>
#include <utility>

namespace {
    /** @brief Checks the default caption safe area, including the antialias fringe. */
    void CheckCaptionPlacement(const ImDrawList &draw, int firstVertex, ImVec2 origin, ImVec2 extent) {
        constexpr float antialiasFringe = 1.0F;
        for (int index = firstVertex; index < draw.VtxBuffer.Size; ++index) {
            const auto point = draw.VtxBuffer[index].pos;
            CHECK(point.x >= origin.x + 0.05F * extent.x - antialiasFringe);
            CHECK(point.x <= origin.x + 0.95F * extent.x + antialiasFringe);
            CHECK(point.y >= origin.y + 0.50F * extent.y);
            CHECK(point.y <= origin.y + 0.95F * extent.y + antialiasFringe);
        }
    }

    /** @brief Loads a translation long enough to distinguish it from the authored fallback. */
    void ActivateCaptionTranslation(Horo::Editor::LocalizationService &localization) {
        using namespace Horo::Editor;
        LocalizationCatalog catalog{.locale = LocaleTag{"en-US"}};
        catalog.messages.emplace(MessageKey{"game.dialogue", "hi"}, "Welcome back.");
        REQUIRE(localization.RegisterCatalog(std::move(catalog)));
        REQUIRE(localization.Prepare(LocaleTag{"en-US"}));
        REQUIRE(localization.ActivatePrepared());
    }
}  // namespace

TEST_CASE("Desktop Play caption preview draws localized dialogue inside the viewport", "[unit][editor][viewport][captions]") {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ConfigurationSchema schema;
    for (const auto &setting : MakeCaptionSettingsContribution().settings)
        REQUIRE(schema.Register(setting).HasValue());
    REQUIRE(schema.Seal().HasValue());
    ConfigurationService disabled{schema};
    ConfigurationResolutionRequest settings;
    settings.user.emplace(SettingKey{"accessibility.captions.enabled"}, ConfigurationInputValue{true, {}});
    const SettingKey speakerSetting{"accessibility.captions.show_speaker"};
    const SettingKey soundSetting{"accessibility.captions.show_sound_descriptions"};
    settings.user.emplace(speakerSetting, ConfigurationInputValue{false, {}});
    settings.user.emplace(soundSetting, ConfigurationInputValue{false, {}});
    ConfigurationService enabled{std::move(schema), nullptr, settings};
    LocalizationService localization{Horo::Editor::LocaleTag{"en-US"}};
    const auto message = LocalizedMessageRef::Create(UiMessageKey::Create("game.dialogue", "hi").Value(), "Hi").Value();
    const auto speaker = LocalizedMessageRef::Create(UiMessageKey::Create("game.dialogue", "guide").Value(), "Guide").Value();
    const auto sound = LocalizedMessageRef::Create(UiMessageKey::Create("game.dialogue", "bell").Value(), "Bell rings").Value();
    auto queue = std::move(CaptionCueQueue::Create(1, {message, speaker})).Value();
    auto audio = std::move(CaptionCueQueue::Create(1, {sound}, CaptionProducerKind::AudioOnly)).Value();
    CaptionTimeline timeline;
    REQUIRE(timeline.Reset(1).HasValue());
    REQUIRE(queue->TryEnqueue({{1, 1}, CaptionCueKind::Dialogue, 0, 2, 10, 20}) == CaptionAdmission::Accepted);
    REQUIRE(audio->TryEnqueue({{1, 2}, CaptionCueKind::Sound, 0, 0, 10, 20}) == CaptionAdmission::Accepted);
    REQUIRE(timeline.Drain(*queue) == 0);
    REQUIRE(timeline.Drain(*audio) == 0);

    const Horo::Editor::Tests::HeadlessEditorGuiFixture gui{{900, 600}};
    gui.BeginFrame();
    auto &draw = *ImGui::GetForegroundDrawList();
    const auto &fonts = gui.Fonts();
    const ImVec2 origin{30, 20};
    const ImVec2 extent{800, 500};
    const auto vertices = [&] {
        return draw.VtxBuffer.Size;
    };
    const int initial = vertices();
    DrawViewportPlayCaptions(draw, origin, extent, fonts, {timeline, enabled, localization});
    CHECK(vertices() == initial);

    timeline.BeginFrame(10);
    DrawViewportPlayCaptions(draw, origin, extent, fonts, {timeline, disabled, localization});
    DrawViewportPlayCaptions(draw, origin, {2, 2}, fonts, {timeline, enabled, localization});
    CHECK(vertices() == initial);
    DrawViewportPlayCaptions(draw, origin, extent, fonts, {timeline, enabled, localization});
    const int fallback = vertices();
    REQUIRE(fallback > initial);
    CheckCaptionPlacement(draw, initial, origin, extent);
    ActivateCaptionTranslation(localization);
    DrawViewportPlayCaptions(draw, origin, extent, fonts, {timeline, enabled, localization});
    CHECK(vertices() - fallback > fallback - initial);

    const int translated = vertices();
    const int dialogueVertices = translated - fallback;
    settings.user.at(speakerSetting).value = true;
    REQUIRE(enabled.ResolveAndCommit(settings).HasValue());
    DrawViewportPlayCaptions(draw, origin, extent, fonts, {timeline, enabled, localization});
    const int named = vertices();
    CHECK(named - translated > dialogueVertices);
    CheckCaptionPlacement(draw, translated, origin, extent);

    settings.user.at(speakerSetting).value = false;
    settings.user.at(soundSetting).value = true;
    REQUIRE(enabled.ResolveAndCommit(settings).HasValue());
    DrawViewportPlayCaptions(draw, origin, extent, fonts, {timeline, enabled, localization});
    const int withSound = vertices();
    CHECK(withSound - named > dialogueVertices);
    CheckCaptionPlacement(draw, named, origin, extent);

    timeline.BeginFrame(30);
    DrawViewportPlayCaptions(draw, origin, extent, fonts, {timeline, enabled, localization});
    CHECK(vertices() == withSound);
    REQUIRE(timeline.Reset(0).HasValue());
    CHECK(timeline.NextSessionId() == 2);
    gui.EndFrame();
}
