#include "EditorControlMetadata.h"
#include "Horo/Editor/EditorUiLayout.h"
#include "Horo/Editor/Localization/LocalizationService.h"
#include "editor/screens/workspace/toolbar/WorkspaceToolbar.h"
#include "helpers/editor_ui/HeadlessImGuiFixture.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <filesystem>
#include <imgui_internal.h>
#include <string>

TEST_CASE("Workspace transport buttons dispatch only canonical lifecycle actions from stable slots", "[editor][gui][workspace][toolbar]") {
    using namespace Horo;
    using namespace Horo::Editor;
    Tests::HeadlessEditorGuiFixture fixture;
    LocalizationService localization{LocaleTag{"en-US"}};
    REQUIRE(localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json"));
    REQUIRE(localization.Prepare(LocaleTag{"en-US"}));
    REQUIRE(localization.ActivatePrepared());
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    const std::string projectName{"Very long localized project name — Uzun Proje Adı"};
    WorkspaceToolbarFrame model{.projectName = projectName, .hasProject = true};
    const auto frame = [&](const char *control) {
        fixture.BeginFrame();
        if (control) {
            auto *bar = ImGui::FindWindowByName("##WorkspaceToolbar");
            REQUIRE(bar);
            const auto scope = ImHashStr(control, 0, bar->ID);
            const auto id = ImHashStr("##icon-button", 0, scope);
            ImGui::FocusWindow(bar);
            ImGui::SetFocusID(id, bar);
            auto &gui = *ImGui::GetCurrentContext();
            gui.NavLayer = ImGuiNavLayer_Main;
            gui.NavActivateId = gui.NavActivateDownId = gui.NavActivatePressedId = id;
        }
        const auto action = DrawWorkspaceProjectToolbar({0, 0}, {1280, Ui::ScaledLayoutValue(kWorkspaceToolbarHeight)}, model, localization,
                                                        fixture.Fonts());
        fixture.EndFrame();
        return action;
    };
    frame(nullptr);
    frame(nullptr);
    {
        const auto *bar = ImGui::FindWindowByName("##WorkspaceToolbar");
        REQUIRE(bar);
        auto disabledTone = Theme::Text();
        disabledTone.w *= 0.45F;
        const ImU32 disabledColor = Theme::U32(disabledTone);
        float top = 1000.0F;
        float bottom = -1000.0F;
        for (const auto &vertex : bar->DrawList->VtxBuffer) {
            if (vertex.col == disabledColor) {
                top = std::min(top, vertex.pos.y);
                bottom = std::max(bottom, vertex.pos.y);
            }
        }
        REQUIRE(bottom > top);
        CHECK((top + bottom) * 0.5F == Catch::Approx(bar->Pos.y + bar->Size.y * 0.5F).margin(0.6F));
    }

    struct Scenario {
        EditorPlayState state;
        const char *control;
        WorkspaceToolbarAction expected;
    };

    const std::array scenarios{Scenario{EditorPlayState::Idle, "workspace_play_toggle", WorkspaceToolbarAction::Start},
                               Scenario{EditorPlayState::Playing, "workspace_play_toggle", WorkspaceToolbarAction::Stop},
                               Scenario{EditorPlayState::Paused, "workspace_play_toggle", WorkspaceToolbarAction::Stop},
                               Scenario{EditorPlayState::Playing, "workspace_play_pause", WorkspaceToolbarAction::Pause},
                               Scenario{EditorPlayState::Paused, "workspace_play_pause", WorkspaceToolbarAction::Resume},
                               Scenario{EditorPlayState::Paused, "workspace_play_step", WorkspaceToolbarAction::Step},
                               Scenario{EditorPlayState::Idle, "workspace_play_step", WorkspaceToolbarAction::None},
                               Scenario{EditorPlayState::Playing, "workspace_play_step", WorkspaceToolbarAction::None},
                               Scenario{EditorPlayState::Starting, "workspace_play_toggle", WorkspaceToolbarAction::None},
                               Scenario{EditorPlayState::Stopping, "workspace_play_pause", WorkspaceToolbarAction::None},
                               Scenario{EditorPlayState::Failed, "workspace_play_toggle", WorkspaceToolbarAction::Start}};
    for (const auto &scenario : scenarios) {
        model.playState = scenario.state;
        INFO(static_cast<int>(scenario.state) << " " << scenario.control);
        CHECK(frame(scenario.control) == scenario.expected);
    }
    for (const float width : {360.0F, 640.0F, 1280.0F}) {
        fixture.BeginFrame();
        static_cast<void>(DrawWorkspaceProjectToolbar({0, 0}, {width, Ui::ScaledLayoutValue(kWorkspaceToolbarHeight)}, model, localization,
                                                      fixture.Fonts()));
        fixture.EndFrame();
        const auto *bar = ImGui::FindWindowByName("##WorkspaceToolbar");
        REQUIRE(bar);
        CHECK(bar->ScrollMax.x == 0.0F);
    }
    model.hasProject = false;
    model.playState = EditorPlayState::Idle;
    CHECK(frame("workspace_play_toggle") == WorkspaceToolbarAction::None);
}

TEST_CASE("Workspace transport fits its allocated row with localized project and profiles", "[editor][gui][workspace][toolbar]") {
    using namespace Horo::Editor;
    const float width = GENERATE(360.0F, 1000.0F, 1280.0F);
    const int scale = GENERATE(100, 150);
    const auto locale = GENERATE("en-US", "tr-TR");
    Tests::HeadlessEditorGuiFixture fixture{{width, 800}};
    LocalizationService localization{LocaleTag{"en-US"}};
    REQUIRE(localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" /
                                         (std::string{locale} + ".json")));
    REQUIRE(localization.Prepare(LocaleTag{locale}));
    REQUIRE(localization.ActivatePrepared());
    Theme::Apply(ImGui::GetStyle());
    Theme::ApplyUiScale(scale, 1.0F);
    const std::string projectName{"Very long localized project name — Uzun Proje Adı"};
    const WorkspaceToolbarFrame model{.projectName = projectName, .hasProject = true};
    Detail::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(ImGui::GetCurrentContext()));
    for (int frame = 0; frame < 3; ++frame) {
        fixture.BeginFrame();
        CHECK(DrawWorkspaceProjectToolbar({0, 0}, {width, Ui::ScaledLayoutValue(kWorkspaceToolbarHeight)}, model, localization,
                                          fixture.Fonts()) == WorkspaceToolbarAction::None);
        fixture.EndFrame();
    }
    const auto *toolbar = ImGui::FindWindowByName("##WorkspaceToolbar");
    REQUIRE(toolbar);
    CHECK(toolbar->ScrollMax.x == 0.0F);
    CHECK(toolbar->ScrollMax.y == 0.0F);
    CHECK(toolbar->Size.y >= Ui::ScaledLayoutValue(32));

    const auto metadata = capture.Frame();
    REQUIRE(metadata.status == Detail::EditorControlMetadataStatus::Complete);
    float transportLeft = width;
    float transportRight = 0.0F;
    for (const auto key : {"web_workspace.toolbar.play", "workspace.play.pause", "workspace.play.step"}) {
        const auto &label = localization.Get("editor", key);
        const auto control = std::ranges::find_if(metadata.controls, [&](const auto &entry) {
            return entry.window == toolbar->ID && metadata.Text(entry.name) == label;
        });
        REQUIRE(control != metadata.controls.end());
        CHECK(control->bounds[0] >= toolbar->Pos.x);
        CHECK(control->bounds[1] >= toolbar->Pos.y);
        CHECK(control->bounds[2] <= toolbar->Pos.x + toolbar->Size.x);
        CHECK(control->bounds[3] <= toolbar->Pos.y + toolbar->Size.y);
        transportLeft = std::min(transportLeft, control->bounds[0]);
        transportRight = std::max(transportRight, control->bounds[2]);
    }
    if (width >= 1000.0F) {
        CHECK((transportLeft + transportRight) * 0.5F == Catch::Approx(width * 0.5F).margin(1.0F));
        const auto &profileLabel = localization.Get("editor", "workspace.play_topology.button");
        const auto profile = std::ranges::find_if(metadata.controls, [&](const auto &entry) {
            return entry.window == toolbar->ID && metadata.Text(entry.name) == profileLabel;
        });
        REQUIRE(profile != metadata.controls.end());
        CHECK(profile->bounds[0] > transportRight);
        CHECK(profile->bounds[2] == Catch::Approx(toolbar->Pos.x + width - Ui::ScaledLayoutValue(12)).margin(1.0F));
        CHECK((profile->bounds[1] + profile->bounds[3]) * 0.5F == Catch::Approx(toolbar->Pos.y + toolbar->Size.y * 0.5F).margin(1.0F));
    }
}
