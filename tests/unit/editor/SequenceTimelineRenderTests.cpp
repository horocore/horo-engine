#include "Horo/Editor/SequenceTimelineControl.h"
#include "SequenceDocumentTestSupport.h"

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <imgui.h>

namespace {
    struct TimelineFixture {
        Horo::Editor::Theme::Fonts fonts;

        TimelineFixture() {
            ImGui::CreateContext();
            auto &io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DisplaySize = {1200, 900};
            io.DeltaTime = 1.0F / 60.0F;
            auto *font = io.Fonts->AddFontDefault();
            REQUIRE(io.Fonts->Build());
            fonts = {.sans = font, .sansCompact = font, .sansEmphasis = font, .icon = font};
        }

        ~TimelineFixture() {
            ImGui::DestroyContext();
        }
    };
}  // namespace

TEST_CASE_METHOD(TimelineFixture, "Shared sequence timeline renders long localized labels at narrow widths in both theme layers",
                 "[unit][editor][sequence][render]") {
    using namespace Horo::Editor;
    Ui::SequenceTimelineLabels labels;
    labels.zoom = labels.scroll = labels.playhead = labels.noContext = labels.unavailable = labels.empty =
        "Uzun yerelleştirilmiş zaman çizelgesi denetim açıklaması";
    labels.trackTypes.fill(labels.zoom);
    const auto source = SequenceDocumentTests::Asset();
    const auto authored = source.Data();
    SequenceTimelineState state;
    for (const auto preset : {Theme::Preset::HoroDark, Theme::Preset::Light}) {
        Theme::SetThemePreset(preset);
        Theme::ApplyCurrentTheme();
        CHECK(ImGui::GetStyle().Colors[ImGuiCol_Text].x == Theme::GetActiveTokens().colors.textPrimary.x);
        for (const float width : {240.0F, 900.0F}) {
            // Two frames resolve child/table sizing before inspecting rendered vertices.
            for (int frame = 0; frame < 2; ++frame) {
                ImGui::NewFrame();
                ImGui::SetNextWindowPos({0, 0});
                ImGui::SetNextWindowSize({width, 800});
                ImGui::Begin("Timeline", nullptr, ImGuiWindowFlags_NoSavedSettings);
                CHECK_FALSE(Ui::SequenceTimeline(source, state, labels, fonts));
                ImGui::End();
                ImGui::Render();
            }
            const auto *draw = ImGui::GetDrawData();
            REQUIRE(draw);
            CHECK(draw->TotalVtxCount > 0);
            bool laneColor = false;
            for (int list = 0; list < draw->CmdListsCount; ++list) {
                for (const auto &vertex : draw->CmdLists[list]->VtxBuffer) {
                    CHECK(std::isfinite(vertex.pos.x));
                    CHECK(std::isfinite(vertex.pos.y));
                    laneColor = laneColor || vertex.col == Theme::U32(Theme::Bg2());
                }
            }
            CHECK(laneColor);
            CHECK(source.Data() == authored);
        }
    }
    Theme::SetThemePreset(Theme::Preset::HoroDark);
}

TEST_CASE_METHOD(TimelineFixture, "Keyboard navigation scrubs focused sequence lanes and follows the playhead without editing the asset",
                 "[unit][editor][sequence][keyboard]") {
    using namespace Horo::Editor;
    auto &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    const auto source = SequenceDocumentTests::Asset();
    const auto authored = source.Data();
    SequenceTimelineState state{.firstFrame = 10, .playhead = 19, .zoom = 24.0};
    const auto draw = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({800, 700});
        ImGui::Begin("Timeline", nullptr, ImGuiWindowFlags_NoSavedSettings);
        const bool changed = Ui::SequenceTimeline(source, state, {}, fonts);
        ImGui::End();
        ImGui::Render();
        return changed;
    };
    const auto press = [&](const ImGuiKey key) {
        io.AddKeyEvent(key, true);
        const bool changed = draw();
        io.AddKeyEvent(key, false);
        CHECK_FALSE(draw());
        return changed;
    };

    CHECK_FALSE(draw());
    CHECK_FALSE(draw());
    // Tab through zoom, scroll and playhead, then enter the scrollable track table.
    for (int step = 0; step < 4; ++step)
        CHECK_FALSE(press(ImGuiKey_Tab));
    CHECK_FALSE(press(ImGuiKey_Enter));
    CHECK_FALSE(draw());
    CHECK(press(ImGuiKey_RightArrow));
    CHECK(state.playhead == 20);
    CHECK(state.firstFrame == 11);
    CHECK(press(ImGuiKey_End));
    CHECK(state.playhead == 239);
    CHECK(state.firstFrame == 230);
    CHECK_FALSE(press(ImGuiKey_RightArrow));
    CHECK(press(ImGuiKey_LeftArrow));
    CHECK(state.playhead == 238);
    CHECK(press(ImGuiKey_Home));
    CHECK(state.playhead == 0);
    CHECK(state.firstFrame == 0);
    CHECK_FALSE(press(ImGuiKey_LeftArrow));
    CHECK_FALSE(press(ImGuiKey_DownArrow));
    CHECK(press(ImGuiKey_RightArrow));
    CHECK(state.playhead == 1);
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    CHECK_FALSE(press(ImGuiKey_RightArrow));
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    CHECK_FALSE(draw());
    CHECK(state.playhead == 1);
    CHECK_FALSE(press(ImGuiKey_Escape));
    CHECK_FALSE(press(ImGuiKey_RightArrow));
    CHECK(state.playhead == 1);
    CHECK(source.Data() == authored);
}
