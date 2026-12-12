#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/Localization/LocalizationService.h"
#include "Horo/Foundation/DataBus.h"
#include "editor/modals/play_topology/PlayTopologyModal.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <fstream>
#include <imgui_internal.h>
#include <limits>

using namespace Horo;
using namespace Horo::Editor;

namespace {
    struct Harness final {
        Harness()
            : localization(LocaleTag{"en-US"}), theme{fonts}, context{.engineEvents = engineEvents,
                                                                      .editorEvents = editorEvents,
                                                                      .localization = localization,
                                                                      .theme = theme,
                                                                      .settings = settings},
              modalHost(editorEvents, input),
              root(std::filesystem::temp_directory_path() /
                   ("horo-topology-modal-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
            ImGui::CreateContext();
            auto &io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.DeltaTime = 1.0F / 60;
            auto *font = io.Fonts->AddFontDefault();
            (void)io.Fonts->Build();
            fonts = {.sans = font, .sansCompact = font, .sansEmphasis = font};
            std::filesystem::create_directories(root);
            for (const auto *locale : {"en-US", "tr-TR"})
                REQUIRE(localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" /
                                                     (std::string{locale} + ".json")));
            REQUIRE(localization.Prepare(LocaleTag{"en-US"}));
            REQUIRE(localization.ActivatePrepared());
        }

        ~Harness() {
            (void)modalHost.RequestCloseAllForShutdown();
            ImGui::DestroyContext();
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }

        void Open() {
            auto store = std::make_unique<Application::PlayTopologyStore>(files, root / "project.json", root / "user.json");
            REQUIRE(modalHost.OpenRoot(std::make_unique<PlayTopologyModal>(context, std::move(store))).HasValue());
        }

        void Draw(const ImVec2 size = {320, 600}) {
            ImGui::GetIO().DisplaySize = size;
            ImGui::NewFrame();
            modalHost.Draw();
            ImGui::Render();
        }

        /** @brief Locate the active child even while the previous page remains cached by ImGui. */
        ImGuiWindow *Window(std::string_view suffix) const {
            for (auto *window : ImGui::GetCurrentContext()->Windows)
                if (window->Active && std::string_view{window->Name}.find(suffix) != std::string_view::npos)
                    return window;
            return nullptr;
        }

        /** @brief Drive the actual localized shared control, scrolling the body to its trailing actions if requested. */
        void Activate(const char *child, const char *key, bool bottom = false, int row = -1) {
            auto *window = Window(child);
            REQUIRE(window);
            ImGui::SetScrollY(window, bottom ? window->ScrollMax.y : 0.0F);
            Draw();
            const auto &label = localization.Get("editor", std::string{"workspace.play_topology."} + key);
            ImGui::ActivateItemByID(row < 0 ? window->GetID(label.c_str()) : ImHashStr(label.c_str(), 0, window->GetID(row)));
            Draw();
            Draw();
        }

        /** @brief Seed distinct project and machine documents through the application command boundary. */
        void Seed(std::uint64_t preset = 21, std::vector<Application::PlayConditionStep> timeline = {}) {
            Application::PlayTopologyStore store(files, root / "project.json", root / "user.json");
            REQUIRE(store.Reload().HasValue());
            const Application::PlayTopologyProfile profile{1,
                                                           "Preview",
                                                           Application::PlayTopologyKind::Listen,
                                                           1,
                                                           1,
                                                           "assets/scenes/main.horo",
                                                           Network::NetworkTransportProviderId::Create(17).Value(),
                                                           7777,
                                                           preset};
            REQUIRE(store.SaveProfile(1, profile).HasValue());
            REQUIRE(store.SaveProjectPresets(2, {{9, 1}, {21, 7, 3, 200, 300, 400, 1024, std::move(timeline)}}).HasValue());
            REQUIRE(store.SaveUserPresets(1, {{9, 2}}).HasValue());
            Open();
            Draw();
            Draw();
        }

        /** @brief Replace latency at the top of the narrow form or a timeline tick at the bottom. */
        void EditNumber(const char *expected, const char *replacement, int tickRow = -1) {
            auto *body = Window("##ConditionBody");
            REQUIRE(body);
            ImGui::SetScrollY(body, tickRow < 0 ? 0.0F : body->ScrollMax.y);
            Draw();
            const auto id = tickRow < 0 ? body->GetID("##ConditionLatency") : ImHashStr("##ConditionTick", 0, body->GetID(tickRow));
            ImGui::ActivateItemByID(id);
            Draw();
            auto *input = ImGui::GetInputTextState(id);
            REQUIRE(input);
            REQUIRE(std::string_view(input->TextA.Data) == expected);
            input->SelectAll();
            ImGui::GetIO().AddInputCharactersUTF8(replacement);
            Draw();
            REQUIRE(std::string_view(input->TextA.Data) == replacement);
        }

        /** @brief Exercise the same popup and option IDs as the shared combo control. */
        void ChooseAction(int row, Application::PlayConditionAction action) {
            auto *body = Window("##ConditionBody");
            REQUIRE(body);
            ImGui::SetScrollY(body, body->ScrollMax.y);
            Draw();
            const auto scope = ImHashStr("##ConditionAction", 0, body->GetID(row));
            ImGui::ActivateItemByID(ImHashStr("Combo#####ConditionAction", 0, scope));
            Draw();
            Draw();
            const auto &popups = ImGui::GetCurrentContext()->OpenPopupStack;
            REQUIRE_FALSE(popups.empty());
            auto *popup = popups.back().Window;
            REQUIRE(popup);
            const auto index = static_cast<int>(action);
            ImGui::ActivateItemByID(ImHashStr(("###combo_option_" + std::to_string(index)).c_str(), 0, popup->GetID(index)));
            Draw();
            Draw();
        }

        EngineDataBus engineEvents;
        EditorDataBus editorEvents;
        LocalizationService localization;
        Theme::Fonts fonts;
        ThemeContext theme;
        EditorSettingsSnapshot settings;
        EditorGuiContext context;
        Input::InputRouter input;
        EditorModalHost modalHost;
        NativeDurableFileSystem files;
        std::filesystem::path root;
    };
}  // namespace

TEST_CASE("Play profile modal supports narrow localized cancelled and shutdown lifecycles", "[editor][gui][network][play_topology]") {
    Harness harness;
    for (const auto *locale : {"en-US", "tr-TR"}) {
        REQUIRE(harness.localization.Prepare(LocaleTag{locale}));
        REQUIRE(harness.localization.ActivatePrepared());
        for (const auto *key : {"title",
                                "invalid",
                                "stale",
                                "storage",
                                "save_project",
                                "save_compact",
                                "save_user",
                                "user_hint",
                                "clients",
                                "project_conditions",
                                "user_conditions",
                                "preset_id",
                                "preset_hint",
                                "project_hint",
                                "override_hint",
                                "latency",
                                "jitter",
                                "loss",
                                "duplicate",
                                "reorder",
                                "bandwidth",
                                "rates_hint",
                                "timeline",
                                "timeline_hint",
                                "step_tick",
                                "step_action",
                                "step_clear",
                                "step_congested",
                                "step_blackout",
                                "step_restore",
                                "step_stall",
                                "step_resume",
                                "step_disconnect",
                                "step_restart",
                                "remove_step",
                                "add_step",
                                "invalid_timeline",
                                "invalid_conditions",
                                "preset_limit",
                                "remove_conditions",
                                "save_conditions",
                                "back"})
            CHECK_FALSE(harness.localization.Get("editor", std::string{"workspace.play_topology."} + key).starts_with("[missing:"));
        harness.Open();
        harness.Draw();
        harness.Draw();
        bool found{};
        for (const auto *window : ImGui::GetCurrentContext()->Windows) {
            if (std::string_view{window->Name}.find("PlayTopologyProfiles") == std::string_view::npos)
                continue;
            INFO("locale: " << locale << ", window: " << window->Name);
            CHECK(window->Size.x <= 320);
            CHECK(window->ScrollMax.x == 0);
            found = true;
        }
        CHECK(found);
        REQUIRE(harness.modalHost.RequestClose(*harness.modalHost.TopModalId(), ModalCloseReason::Cancelled).HasValue());
        harness.modalHost.OnUpdate(0);
        CHECK_FALSE(std::filesystem::exists(harness.root / "project.json"));
        CHECK_FALSE(std::filesystem::exists(harness.root / "user.json"));
    }
}

TEST_CASE("Play profile modal displays storage failure with persistence disabled", "[editor][gui][network][play_topology]") {
    Harness harness;
    {
        std::ofstream file(harness.root / "project.json");
        file << "{}";
    }
    harness.Open();
    harness.Draw();
    harness.Draw();
    CHECK(std::filesystem::file_size(harness.root / "project.json") == 2);
    CHECK_FALSE(std::filesystem::exists(harness.root / "user.json"));
    REQUIRE(harness.modalHost.RequestCloseAllForShutdown().HasValue());
}

TEST_CASE("Play profile form uses padded responsive columns and compact footer actions", "[editor][gui][network][play_topology]") {
    for (const auto *locale : {"en-US", "tr-TR"}) {
        for (const float width : {320.0F, 900.0F}) {
            Harness harness;
            REQUIRE(harness.localization.Prepare(LocaleTag{locale}));
            REQUIRE(harness.localization.ActivatePrepared());
            harness.Open();
            harness.Draw({width, 700});
            harness.Draw({width, 700});
            ImGuiWindow *body{}, *footer{};
            for (auto *window : ImGui::GetCurrentContext()->Windows) {
                const std::string_view name{window->Name};
                if (name.find("PlayTopologyProfiles") == std::string_view::npos)
                    continue;
                if (name.find("##TopologyBody") != std::string_view::npos)
                    body = window;
                if (name.find("##ModalFooter") != std::string_view::npos)
                    footer = window;
                CHECK(window->ScrollMax.x == 0);
            }
            REQUIRE(body);
            REQUIRE(footer);
            CHECK(body->WindowPadding.x >= 20);
            CHECK(body->WindowPadding.y >= 14);
            const auto *table = ImGui::GetCurrentContext()->Tables.GetByKey(body->GetID("##TopologyIdentity"));
            if (width == 900) {
                REQUIRE(table);
                REQUIRE(table->ColumnsCount == 2);
                CHECK(table->Columns[0].WidthGiven == Catch::Approx(table->Columns[1].WidthGiven).margin(1));
                float leftLabelY = 10000, rightLabelY = 10000;
                for (const auto &vertex : body->DrawList->VtxBuffer) {
                    if (vertex.col != Theme::U32(Theme::Dim()))
                        continue;
                    if (vertex.pos.x >= table->Columns[0].WorkMinX && vertex.pos.x < table->Columns[0].WorkMaxX)
                        leftLabelY = std::min(leftLabelY, vertex.pos.y);
                    if (vertex.pos.x >= table->Columns[1].WorkMinX && vertex.pos.x < table->Columns[1].WorkMaxX)
                        rightLabelY = std::min(rightLabelY, vertex.pos.y);
                }
                REQUIRE(leftLabelY < 10000);
                REQUIRE(rightLabelY < 10000);
                CHECK(leftLabelY == Catch::Approx(rightLabelY).margin(1));
            } else {
                CHECK(table == nullptr);
            }
            ImRect closeBounds{{10000, 10000}, {-10000, -10000}};
            for (const auto &vertex : footer->DrawList->VtxBuffer)
                if (vertex.col == Theme::U32(Theme::Bg3()))
                    closeBounds.Add(vertex.pos);
            REQUIRE(closeBounds.GetWidth() > 0);
            CHECK(closeBounds.GetWidth() < footer->Size.x * 0.5F);
            CHECK(closeBounds.Min.x >= footer->Pos.x + 20);
            CHECK_FALSE(std::filesystem::exists(harness.root / "project.json"));
            CHECK_FALSE(std::filesystem::exists(harness.root / "user.json"));
        }
    }
}

TEST_CASE("Custom preview conditions edit only the chosen scope and preserve other preset identities",
          "[editor][gui][network][play_topology]") {
    for (const auto *locale : {"en-US", "tr-TR"}) {
        Harness harness;
        REQUIRE(harness.localization.Prepare(LocaleTag{locale}));
        REQUIRE(harness.localization.ActivatePrepared());
        harness.Seed(21, {{2, Application::PlayConditionAction::Stall}, {10, Application::PlayConditionAction::Resume}});
        Application::PlayTopologyStore disk(harness.files, harness.root / "project.json", harness.root / "user.json");
        REQUIRE(disk.Reload().HasValue());
        const auto project = disk.Project();
        const auto user = disk.User();

        harness.Activate("##TopologyBody", "project_conditions", true);
        REQUIRE(harness.Window("##ConditionBody"));
        CHECK(harness.Window("##ConditionBody")->ScrollMax.x == 0);
        harness.EditNumber("7", "4294967295");
        harness.Activate("##ModalFooter", "save_conditions");
        REQUIRE(harness.Window("##ConditionBody"));
        REQUIRE(disk.Reload().HasValue());
        CHECK(disk.Project() == project);
        harness.EditNumber("4294967295", "11");
        harness.Activate("##ModalFooter", "save_conditions");
        REQUIRE(harness.Window("##TopologyBody"));
        REQUIRE(disk.Reload().HasValue());
        auto changed = project;
        ++changed.revision;
        changed.presets.back().latencyTicks = 11;
        CHECK(disk.Project() == changed);
        CHECK(disk.User() == user);

        harness.Activate("##TopologyBody", "user_conditions", true);
        harness.EditNumber("0", "12");
        harness.Activate("##ModalFooter", "back");
        REQUIRE(disk.Reload().HasValue());
        CHECK(disk.User() == user);
        harness.Activate("##TopologyBody", "user_conditions", true);
        harness.EditNumber("0", "13");
        harness.Activate("##ModalFooter", "save_conditions");
        REQUIRE(disk.Reload().HasValue());
        auto local = user;
        ++local.revision;
        local.presets.push_back({21, 13});
        CHECK(disk.User() == local);
        CHECK(disk.Project() == changed);

        harness.Activate("##TopologyBody", "user_conditions", true);
        harness.Activate("##ConditionBody", "remove_conditions");
        REQUIRE(disk.Reload().HasValue());
        CHECK(disk.User() == local);
        harness.Activate("##ModalFooter", "save_conditions");
        REQUIRE(disk.Reload().HasValue());
        CHECK(disk.User().presets == user.presets);
        CHECK(disk.Project() == changed);
    }
}

TEST_CASE("A stale preset edit keeps its draft until explicit reload and never overwrites external changes",
          "[editor][gui][network][play_topology]") {
    Harness harness;
    harness.Seed();
    harness.Activate("##TopologyBody", "project_conditions", true);
    harness.EditNumber("7", "8");
    Application::PlayTopologyStore other(harness.files, harness.root / "project.json", harness.root / "user.json");
    REQUIRE(other.Reload().HasValue());
    const auto published = other.SaveProjectPresets(other.Project().revision, {{21, 15}}).Value();
    harness.Activate("##ModalFooter", "save_conditions");
    harness.EditNumber("8", "9");
    REQUIRE(other.Reload().HasValue());
    CHECK(other.Project() == published);
    harness.Activate("##ConditionBody", "reload", true);
    harness.Activate("##TopologyBody", "project_conditions", true);
    harness.EditNumber("15", "16");
    REQUIRE(harness.modalHost.RequestCloseAllForShutdown().HasValue());
    REQUIRE(other.Reload().HasValue());
    CHECK(other.Project() == published);
}

TEST_CASE("A network profile without a preset cannot accidentally author conditions", "[editor][gui][network][play_topology]") {
    Harness harness;
    harness.Seed(0);
    for (const auto *action : {"project_conditions", "user_conditions"}) {
        harness.Activate("##TopologyBody", action, true);
        CHECK_FALSE(harness.Window("##ConditionBody"));
        CHECK(harness.Window("##TopologyBody"));
    }
}

TEST_CASE("Play profile footer actions remain reachable at high display scale", "[editor][gui][network][play_topology][net_ux]") {
    Harness harness;
    REQUIRE(harness.localization.Prepare(LocaleTag{"tr-TR"}));
    REQUIRE(harness.localization.ActivatePrepared());
    harness.Open();
    for (const float scale : {1.0F, 1.25F, 2.0F}) {
        CAPTURE(scale);
        Theme::ApplyUiScale(100, scale);
        ImGui::GetIO().DisplayFramebufferScale = {scale, scale};
        harness.Draw({500, 900});
        harness.Draw({500, 900});
        auto *footer = harness.Window("##ModalFooter");
        REQUIRE(footer);
        CHECK(footer->ScrollMax.x == 0);
        CHECK(footer->DC.CursorMaxPos.y <= footer->Pos.y + footer->Size.y);
        auto *body = harness.Window("##TopologyBody");
        REQUIRE(body);
        CHECK(body->ScrollMax.x == 0);
    }
    Theme::ApplyUiScale(100, 1.0F);
}

TEST_CASE("Keyboard port edits cannot publish invalid values or change user overrides", "[editor][gui][network][play_topology][net_ux]") {
    Harness harness;
    harness.Seed();
    Application::PlayTopologyStore disk(harness.files, harness.root / "project.json", harness.root / "user.json");
    REQUIRE(disk.Reload().HasValue());
    auto expected = disk.Project();
    const auto user = disk.User();
    for (const char *text : {"0", "65536", "65535"}) {
        CAPTURE(text);
        auto *body = harness.Window("##TopologyBody");
        REQUIRE(body);
        ImGui::SetScrollY(body, body->ScrollMax.y * 0.5F);
        harness.Draw();
        const auto id = body->GetID("##TopologyPort");
        ImGui::ActivateItemByID(id);
        harness.Draw();
        REQUIRE(ImGui::GetActiveID() == id);
        auto *input = ImGui::GetInputTextState(id);
        REQUIRE(input);
        input->SelectAll();
        ImGui::GetIO().AddInputCharactersUTF8(text);
        harness.Draw();
        REQUIRE(std::string_view(input->TextA.Data) == text);
        harness.Activate("##ModalFooter", "save_project");
        REQUIRE(disk.Reload().HasValue());
        if (std::string_view(text) == "65535") {
            ++expected.revision;
            expected.profiles.front().port = 65535;
        }
        CHECK(disk.Project() == expected);
        CHECK(disk.User() == user);
    }
}

TEST_CASE("Preview timeline validates draft ticks and publishes only the selected machine override",
          "[editor][gui][network][play_topology][timeline]") {
    for (const auto *locale : {"en-US", "tr-TR"}) {
        Harness harness;
        REQUIRE(harness.localization.Prepare(LocaleTag{locale}));
        REQUIRE(harness.localization.ActivatePrepared());
        harness.Seed();
        Application::PlayTopologyStore disk(harness.files, harness.root / "project.json", harness.root / "user.json");
        REQUIRE(disk.Reload().HasValue());
        const auto project = disk.Project();
        auto expected = disk.User();

        harness.Activate("##TopologyBody", "user_conditions", true);
        harness.Activate("##ConditionBody", "add_step", true);
        harness.Draw();
        harness.EditNumber("1", "18446744073709551616", 0);
        harness.Activate("##ModalFooter", "save_conditions");
        REQUIRE(disk.Reload().HasValue());
        CHECK(disk.User() == expected);
        harness.EditNumber("18446744073709551616", "7", 0);
        harness.Activate("##ConditionBody", "add_step", true);
        harness.Draw();
        harness.Draw();
        auto *body = harness.Window("##ConditionBody");
        REQUIRE(body);
        CHECK(body->Scroll.y == Catch::Approx(body->ScrollMax.y).margin(1));
        harness.EditNumber("8", "7", 1);
        harness.Activate("##ModalFooter", "save_conditions");
        REQUIRE(disk.Reload().HasValue());
        CHECK(disk.User() == expected);
        harness.Activate("##ConditionBody", "remove_step", true, 1);
        harness.Draw();
        REQUIRE(harness.Window("##ConditionBody"));
        CHECK(harness.Window("##ConditionBody")->ScrollMax.x == 0);
        harness.ChooseAction(0, Application::PlayConditionAction::Resume);
        harness.Activate("##ModalFooter", "save_conditions");
        REQUIRE(disk.Reload().HasValue());
        CHECK(disk.User() == expected);
        harness.ChooseAction(0, Application::PlayConditionAction::Blackout);
        harness.Activate("##ModalFooter", "save_conditions");
        REQUIRE(disk.Reload().HasValue());
        ++expected.revision;
        expected.presets.push_back({.id = 21, .timeline = {{7, Application::PlayConditionAction::Blackout}}});
        CHECK(disk.User() == expected);
        CHECK(disk.Project() == project);
    }
}

TEST_CASE("Preview timeline cannot append past its storage or tick limit", "[editor][gui][network][play_topology][timeline]") {
    for (const auto count : {std::size_t{1}, Application::MaximumPlayConditionSteps}) {
        Harness harness;
        std::vector<Application::PlayConditionStep> steps;
        for (std::size_t index = 0; index < count; ++index)
            steps.push_back({count == 1 ? std::numeric_limits<std::uint64_t>::max() : index + 1, Application::PlayConditionAction::Clear});
        harness.Seed(21, steps);
        Application::PlayTopologyStore disk(harness.files, harness.root / "project.json", harness.root / "user.json");
        REQUIRE(disk.Reload().HasValue());
        auto expected = disk.Project();
        harness.Activate("##TopologyBody", "project_conditions", true);
        harness.EditNumber("7", "8");
        harness.Activate("##ConditionBody", "add_step", true);
        harness.Activate("##ModalFooter", "save_conditions");
        ++expected.revision;
        expected.presets.back().latencyTicks = 8;
        REQUIRE(disk.Reload().HasValue());
        CHECK(disk.Project() == expected);
    }
}
