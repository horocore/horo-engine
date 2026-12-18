#include "Horo/Editor/SequenceTimelineControl.h"
#include "SequenceDocumentTestSupport.h"

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <imgui.h>
#include <utility>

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

    struct LaneKeyboard final {
        const Horo::Cinematic::SequenceAsset &source;
        Horo::Editor::SequenceTimelineState &state;
        const Horo::Editor::Theme::Fonts &fonts;

        bool disabled{};

        bool Draw() const {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({800, 700});
            ImGui::Begin("Timeline", nullptr, ImGuiWindowFlags_NoSavedSettings);
            static const Horo::Editor::Ui::SequenceTimelineLabels labels{.value = "Value",
                                                                         .interpolation = "Interpolation",
                                                                         .modes = {"Constant", "Linear", "Cubic", "Hermite"},
                                                                         .incomingFrames = "Frames",
                                                                         .incoming = "Incoming",
                                                                         .set_key = "Set key",
                                                                         .move_key = "Move key",
                                                                         .delete_key = "Delete key",
                                                                         .solo = "Solo",
                                                                         .mute = "Mute",
                                                                         .sample = "Sample"};
            ImGui::BeginDisabled(disabled);
            const bool changed = Horo::Editor::Ui::SequenceTimeline(source, state, labels, fonts);
            ImGui::EndDisabled();
            ImGui::End();
            ImGui::Render();
            return changed;
        }

        bool Press(ImGuiKey key) const {
            auto &io = ImGui::GetIO();
            io.AddKeyEvent(key, true);
            const bool changed = Draw();
            io.AddKeyEvent(key, false);
            CHECK_FALSE(Draw());
            return changed;
        }

        Horo::Editor::SequenceEdit ActivateEdit() const {
            auto &io = ImGui::GetIO();
            io.AddKeyEvent(ImGuiKey_Enter, true);
            CHECK(Draw());
            const auto requested = std::exchange(state.edit, Horo::Editor::SequenceEdit::None);
            io.AddKeyEvent(ImGuiKey_Enter, false);
            CHECK_FALSE(Draw());
            return requested;
        }

        void FocusTable() const {
            CHECK_FALSE(Draw());
            CHECK_FALSE(Draw());
            // Tab through zoom, scroll and playhead, then enter the scrollable track table.
            for (int step = 0; step < 4; ++step)
                CHECK_FALSE(Press(ImGuiKey_Tab));
            CHECK_FALSE(Press(ImGuiKey_Enter));
            CHECK_FALSE(Draw());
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
    LaneKeyboard keyboard{source, state, fonts};
    keyboard.FocusTable();
    CHECK(keyboard.Press(ImGuiKey_RightArrow));
    CHECK(state.playhead == 20);
    CHECK(state.firstFrame == 11);
    CHECK(keyboard.Press(ImGuiKey_End));
    CHECK(state.playhead == 239);
    CHECK(state.firstFrame == 230);
    CHECK_FALSE(keyboard.Press(ImGuiKey_RightArrow));
    CHECK(keyboard.Press(ImGuiKey_LeftArrow));
    CHECK(state.playhead == 238);
    CHECK(keyboard.Press(ImGuiKey_Home));
    CHECK(state.playhead == 0);
    CHECK(state.firstFrame == 0);
    CHECK_FALSE(keyboard.Press(ImGuiKey_LeftArrow));
    CHECK_FALSE(keyboard.Press(ImGuiKey_DownArrow));
    CHECK(keyboard.Press(ImGuiKey_RightArrow));
    CHECK(state.playhead == 1);
    io.AddKeyEvent(ImGuiMod_Ctrl, true);
    CHECK_FALSE(keyboard.Press(ImGuiKey_RightArrow));
    io.AddKeyEvent(ImGuiMod_Ctrl, false);
    CHECK_FALSE(keyboard.Draw());
    CHECK(state.playhead == 1);
    CHECK_FALSE(keyboard.Press(ImGuiKey_Escape));
    CHECK_FALSE(keyboard.Press(ImGuiKey_RightArrow));
    CHECK(state.playhead == 1);
    CHECK(source.Data() == authored);
}

TEST_CASE_METHOD(TimelineFixture, "Disabling a focused sequence lane blocks scrubbing and selection",
                 "[unit][editor][sequence][keyboard]") {
    using namespace Horo::Editor;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    const auto source = SequenceDocumentTests::Asset();
    SequenceTimelineState state{.firstFrame = 10, .playhead = 19, .zoom = 24.0};
    LaneKeyboard keyboard{source, state, fonts};
    keyboard.FocusTable();
    keyboard.disabled = true;
    SECTION("Scrub") {
        CHECK_FALSE(keyboard.Press(ImGuiKey_RightArrow));
    }
    SECTION("Jump") {
        CHECK_FALSE(keyboard.Press(ImGuiKey_End));
    }
    SECTION("Select with Enter") {
        CHECK_FALSE(keyboard.Press(ImGuiKey_Enter));
    }
    SECTION("Select with Space") {
        CHECK_FALSE(keyboard.Press(ImGuiKey_Space));
    }
    CHECK(state.playhead == 19);
    CHECK(state.firstFrame == 10);
    CHECK(state.selectedTrack == 0);
    CHECK(state.edit == SequenceEdit::None);
    keyboard.disabled = false;
    CHECK_FALSE(keyboard.Draw());
}

TEST_CASE_METHOD(TimelineFixture, "Disabling a timeline during a drag never moves the selected key", "[unit][editor][sequence][render]") {
    using namespace Horo::Editor;
    const auto source = SequenceDocumentTests::Asset();
    SequenceTimelineState state{.playhead = 19,
                                .selectedTrack = source.Data().tracks.front().id.stableValue,
                                .selectedFrame = 0,
                                .draggingKey = true};
    LaneKeyboard keyboard{source, state, fonts, true};
    CHECK(keyboard.Draw());
    CHECK_FALSE(state.draggingKey);
    CHECK(state.edit == SequenceEdit::None);
    keyboard.disabled = false;
    CHECK_FALSE(keyboard.Draw());
    CHECK(state.edit == SequenceEdit::None);
}

TEST_CASE_METHOD(TimelineFixture, "A focused lane can be selected without leaving the current frame",
                 "[unit][editor][sequence][keyboard]") {
    using namespace Horo::Editor;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    auto data = SequenceDocumentTests::Asset().Data();
    auto &track = data.tracks.front();
    track.type = Horo::Cinematic::SequenceTrackType::Property;
    track.keys = {{0, 3.5F}, {15, 2.0F}};
    const auto source = Horo::Cinematic::SequenceAsset::Create(std::move(data)).Value();
    SequenceTimelineState state{.playhead = 0};
    LaneKeyboard keyboard{source, state, fonts};
    keyboard.FocusTable();
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    CHECK_FALSE(keyboard.Press(ImGuiKey_Space));
    CHECK(state.selectedTrack == 0);
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    CHECK_FALSE(keyboard.Draw());
    SECTION("Enter") {
        CHECK(keyboard.Press(ImGuiKey_Enter));
    }
    SECTION("Space") {
        CHECK(keyboard.Press(ImGuiKey_Space));
    }
    CHECK(state.selectedTrack == source.Data().tracks.front().id.stableValue);
    CHECK(state.value == 3.5F);
    CHECK(state.playhead == 0);
    CHECK(state.firstFrame == 0);
    CHECK_FALSE(state.draggingKey);
    CHECK(state.edit == SequenceEdit::None);
    // Traverse value, interpolation and the two incoming tangent fields.
    for (int step = 0; step < 5; ++step)
        CHECK_FALSE(keyboard.Press(ImGuiKey_Tab));
    CHECK(keyboard.ActivateEdit() == SequenceEdit::SetKey);
    CHECK_FALSE(keyboard.Press(ImGuiKey_Tab));
    CHECK(keyboard.ActivateEdit() == SequenceEdit::MoveKey);
    CHECK_FALSE(keyboard.Press(ImGuiKey_Tab));
    CHECK(keyboard.ActivateEdit() == SequenceEdit::DeleteKey);
}
