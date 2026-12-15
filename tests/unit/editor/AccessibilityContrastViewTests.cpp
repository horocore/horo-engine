#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/LocalizationService.h"
#include "editor/screens/workspace/panels/accessibility/AccessibilityContrastView.h"
#include "helpers/editor_ui/HeadlessImGuiFixture.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <filesystem>
#include <imgui_internal.h>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

namespace Horo::Editor {
    TEST_CASE("Editor accessibility review retains only bounded focus transitions", "[editor][accessibility][contrast]") {
        using History = EditorControlFocusHistory;
        History history;
        const Detail::EditorControlMetadataRecord first{.window = 1, .item = 11};
        const Detail::EditorControlMetadataRecord next{.window = 2, .item = 11};
        history.Observe(2, &first, true);
        history.Observe(2, &next, false);
        history.Observe(3, &first, true);
        REQUIRE(history.Size() == 1);
        CHECK(history.Read(0)->state == History::State::Named);
        history.Observe(4, &next, false);
        REQUIRE(history.Size() == 2);
        CHECK(history.Read(1)->state == History::State::Unnamed);
        history.BreakContinuity();
        history.Observe(5, &next, false);
        REQUIRE(history.Size() == 3);
        CHECK(history.Read(2)->frame == 5);

        for (std::uint64_t frame = 6; frame < 6 + History::Capacity; ++frame)
            history.Observe(frame, frame % 2 ? &first : nullptr, true);
        REQUIRE(history.Size() == History::Capacity);
        CHECK(history.Read(0)->frame == 6);
        CHECK(history.Read(0)->state == History::State::NoFocus);
        CHECK(history.Read(History::Capacity - 1)->frame == 5 + History::Capacity);
        CHECK_FALSE(history.Read(History::Capacity));
        history = {};
        CHECK_FALSE(history.Read(0));
        history.Observe(2, &first, true);
        REQUIRE(history.Size() == 1);
    }

    TEST_CASE("Editor review records focused value changes only during continuous inspection", "[editor][accessibility][contrast]") {
        EditorControlFocusHistory history;
        const Detail::EditorControlMetadataRecord control{.window = 7, .item = 9};
        history.Observe(10, &control, true, true);
        REQUIRE(history.Size() == 1);
        CHECK_FALSE(history.Read(0)->valueChanged);
        history.Observe(11, &control, true, true);
        history.Observe(11, &control, true, true);
        history.Observe(12, &control, true);
        REQUIRE(history.Size() == 2);
        CHECK(history.Read(1)->valueChanged);
        CHECK(history.Read(1)->frame == 11);
        history.Observe(14, &control, true, true);
        CHECK(history.Size() == 2);
        history.BreakContinuity();
        history.Observe(15, &control, true, true);
        REQUIRE(history.Size() == 3);
        CHECK_FALSE(history.Read(2)->valueChanged);
        history.Observe(16, nullptr, false, true);
        REQUIRE(history.Size() == 4);
        CHECK_FALSE(history.Read(3)->valueChanged);
    }

    TEST_CASE("Contrast tool rejects intermediate drafts and never reports a previous valid result", "[editor][accessibility][contrast]") {
        ContrastInspectionDraft draft;
        REQUIRE(draft.Evaluate().Value().ratio == Catch::Approx(21));
        draft.foreground = {'#', '7', '7', '7', '7', '7', '7', '\0'};
        draft.background = {'#', 'F', 'F', 'F', 'F', 'F', 'F', '\0'};
        REQUIRE_FALSE(draft.Evaluate().Value().meetsAA);
        draft.size = Accessibility::ContrastTextSize::Large;
        REQUIRE(draft.Evaluate().Value().meetsAA);
        draft.foreground[3] = '\0';
        REQUIRE(draft.Evaluate().HasError());
        draft.foreground[3] = 'g';
        REQUIRE(draft.Evaluate().HasError());
        draft.foreground[3] = '7';
        draft.foreground.back() = '7';
        REQUIRE(draft.Evaluate().HasError());
    }

    TEST_CASE("Theme contrast inspection preserves full token precision and rejects unknown composition",
              "[editor][accessibility][contrast]") {
        const ImVec4 text{0.465F, 0.465F, 0.465F, 1};
        const ImVec4 background{1, 1, 1, 1};
        const auto exact = Accessibility::EvaluateTextContrast({text.x, text.y, text.z}, {1, 1, 1}).Value();
        const auto actual = EvaluateOpaqueContrastPair(text, background, Accessibility::ContrastTextSize::Standard).Value();
        REQUIRE(actual.ratio == exact.ratio);
        REQUIRE(actual.meetsAA == exact.meetsAA);
        auto translucent = text;
        translucent.w = 0.5F;
        REQUIRE(EvaluateOpaqueContrastPair(translucent, background, Accessibility::ContrastTextSize::Standard).HasError());
        translucent = background;
        translucent.w = 0;
        REQUIRE(EvaluateOpaqueContrastPair(text, translucent, Accessibility::ContrastTextSize::Standard).HasError());
        auto invalid = text;
        invalid.x = std::numeric_limits<float>::quiet_NaN();
        REQUIRE(EvaluateOpaqueContrastPair(invalid, background, Accessibility::ContrastTextSize::Standard).HasError());
    }

    TEST_CASE("Theme contrast selections read both active layers and reject unknown or uncomposed pairs",
              "[editor][accessibility][contrast][headless][theme]") {
        Tests::HeadlessEditorGuiFixture fixture;
        const auto category = Accessibility::ContrastTextSize::Standard;
        const std::array pairs{std::pair{Theme::Text(), Theme::Bg0()},
                               std::pair{Theme::Text(), Theme::Bg1()},
                               std::pair{Theme::Text(), Theme::Bg2()},
                               std::pair{Theme::Text(), Theme::Bg3()},
                               std::pair{Theme::Muted(), Theme::Bg0()},
                               std::pair{Theme::Muted(), Theme::Bg2()},
                               std::pair{Theme::Dim(), Theme::Bg3()},
                               std::pair{ImGui::GetStyleColorVec4(ImGuiCol_Text), ImGui::GetStyleColorVec4(ImGuiCol_WindowBg)},
                               std::pair{ImGui::GetStyleColorVec4(ImGuiCol_Text), ImGui::GetStyleColorVec4(ImGuiCol_PopupBg)},
                               std::pair{ImGui::GetStyleColorVec4(ImGuiCol_Text), ImGui::GetStyleColorVec4(ImGuiCol_FrameBg)},
                               std::pair{ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled), ImGui::GetStyleColorVec4(ImGuiCol_WindowBg)}};
        static_assert(pairs.size() == static_cast<std::size_t>(ThemeContrastPair::Count));
        for (std::size_t index = 0; index < pairs.size(); ++index) {
            INFO(index);
            const auto expected = EvaluateOpaqueContrastPair(pairs[index].first, pairs[index].second, category);
            const auto actual = EvaluateThemeContrastPair(static_cast<ThemeContrastPair>(index), category);
            REQUIRE(actual.HasValue() == expected.HasValue());
            if (expected.HasValue()) {
                CHECK(actual.Value().ratio == expected.Value().ratio);
                CHECK(actual.Value().meetsAA == expected.Value().meetsAA);
                CHECK(actual.Value().meetsAAA == expected.Value().meetsAAA);
            }
        }
        REQUIRE(EvaluateThemeContrastPair(ThemeContrastPair::Count, category).HasError());
        REQUIRE(EvaluateThemeContrastPair(static_cast<ThemeContrastPair>(255), category).HasError());
        auto &colors = ImGui::GetStyle().Colors;
        colors[ImGuiCol_Text] = {0, 0, 0, 1};
        colors[ImGuiCol_WindowBg] = {1, 1, 1, 1};
        REQUIRE(EvaluateThemeContrastPair(ThemeContrastPair::NativeTextWindow, category).Value().ratio == Catch::Approx(21));
        colors[ImGuiCol_WindowBg] = {0, 0, 0, 1};
        REQUIRE(EvaluateThemeContrastPair(ThemeContrastPair::NativeTextWindow, category).Value().ratio == Catch::Approx(1));
        colors[ImGuiCol_WindowBg].w = 0.5F;
        REQUIRE(EvaluateThemeContrastPair(ThemeContrastPair::NativeTextWindow, category).HasError());
    }

    TEST_CASE("Theme contrast requires opaque rendering in both style layers", "[editor][accessibility][contrast][headless][theme]") {
        Tests::HeadlessEditorGuiFixture fixture;
        const auto size = Accessibility::ContrastTextSize::Standard;
        auto &style = ImGui::GetStyle();
        style.Colors[ImGuiCol_Text] = {1, 1, 1, 1};
        style.Colors[ImGuiCol_WindowBg] = {0, 0, 0, 1};
        constexpr std::array pairs{ThemeContrastPair::PrimaryRoot, ThemeContrastPair::NativeTextWindow};
        for (const auto pair : pairs)
            REQUIRE(EvaluateThemeContrastPair(pair, size).HasValue());

        for (const float alpha : {0.0F, 0.5F, 1.1F, std::numeric_limits<float>::quiet_NaN()}) {
            style.Alpha = alpha;
            for (const auto pair : pairs)
                CHECK(EvaluateThemeContrastPair(pair, size).HasError());
            CHECK(ContrastInspectionDraft{}.Evaluate().Value().meetsAAA);
        }

        style.Alpha = 1.0F;
        for (const auto pair : pairs)
            CHECK(EvaluateThemeContrastPair(pair, size).HasValue());
    }

    TEST_CASE("Theme contrast retires with its editor context", "[editor][accessibility][contrast][headless][theme]") {
        const auto size = Accessibility::ContrastTextSize::Standard;
        {
            Tests::HeadlessEditorGuiFixture fixture;
            REQUIRE(EvaluateThemeContrastPair(ThemeContrastPair::PrimaryRoot, size).HasValue());
        }
        CHECK(EvaluateThemeContrastPair(ThemeContrastPair::PrimaryRoot, size).HasError());
        CHECK(EvaluateThemeContrastPair(ThemeContrastPair::NativeTextWindow, size).HasError());
        CHECK(ContrastInspectionDraft{}.Evaluate().Value().meetsAAA);
    }

    TEST_CASE("Control inspection observes complete editor frames only while enabled", "[editor][accessibility][contrast][headless]") {
        Tests::HeadlessEditorGuiFixture fixture;
        LocalizationService localization{LocaleTag{"en-US"}};
        const AccessibilityContrastContext context{localization, fixture.Fonts()};
        const auto catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json";
        REQUIRE(localization.LoadCatalogFile(catalog));
        REQUIRE(localization.Prepare({"en-US"}));
        REQUIRE(localization.ActivatePrepared());
        AccessibilityContrastView view;
        int value = 1;
        const auto draw = [&](const bool focusControl = false) {
            fixture.BeginFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({640, 650});
            ImGui::Begin("Control inspection test");
            if (focusControl)
                ImGui::SetFocusID(ImGui::GetID("QA control"), ImGui::GetCurrentWindow());
            Ui::InputIntControl("QA control", &value, fixture.Fonts(), false);
            ImGui::LogToBuffer();
            view.Draw(ImGui::GetContentRegionAvail(), context);
            const std::string output{ImGui::GetCurrentContext()->LogBuffer.c_str()};
            ImGui::LogFinish();
            ImGui::End();
            fixture.EndFrame();
            return output;
        };

        using enum Detail::EditorControlMetadataStatus;
        Detail::EditorControlMetadataCapture host;
        const bool hosted = GENERATE(false, true);
        CAPTURE(hosted);
        if (hosted) {
            REQUIRE(host.Bind(ImGui::GetCurrentContext()));
            static_cast<void>(draw(true));
        }
        CHECK(draw().find("Inspect editor controls") != std::string::npos);
        CHECK(Detail::CurrentEditorControlMetadata().status == (hosted ? Complete : NoFrame));
        auto &windows = ImGui::GetCurrentContext()->Windows;
        const auto child = std::ranges::find_if(windows, [](const ImGuiWindow *window) {
            return window->Active && std::string_view{window->Name}.find("##ContrastInspection") != std::string_view::npos;
        });
        REQUIRE(child != windows.end());
        ImGui::FocusWindow(*child);
        ImGui::ActivateItemByID(ImHashStr("###ControlInspectionToggle", 0, (*child)->IDStack.back()));
        CHECK(draw().find("Waiting for a complete editor frame") != std::string::npos);
        CHECK(draw(true).find("Shared controls observed") == std::string::npos);
        const auto frame = Detail::CurrentEditorControlMetadata();
        REQUIRE(frame.status == Complete);
        CHECK(std::ranges::any_of(frame.controls, [&frame](const auto &control) {
            return frame.Text(control.name) == "QA control";
        }));
        const auto inspection = draw();
        CHECK(inspection.find("Shared controls observed") != std::string::npos);
        CHECK(inspection.find("Focused control QA control") != std::string::npos);
        CHECK(inspection.find("Focused control value changed") == std::string::npos);
        value = 12345678;
        static_cast<void>(draw(true));
        const auto changed = draw(true);
        CHECK(changed.find("Focused control value changed") != std::string::npos);
        CHECK(changed.find("12345678") == std::string::npos);

        if (hosted) {
            const auto prior = host.Frame().sequence;
            REQUIRE(host.Bind(ImGui::GetCurrentContext()));
            CHECK(draw().find("Stop inspection") != std::string::npos);
            CHECK(host.Frame().sequence == prior + 1);
            SECTION("Withdrawal preserves the active host binding") {
                const auto binding = Detail::EditorControlMetadataCapture::CurrentBinding();
                view.Withdraw(nullptr);
                CHECK(Detail::EditorControlMetadataCapture::CurrentBinding() == binding);
            }
            SECTION("A new host binding requires a fresh opt-in") {
                host.Unbind();
                REQUIRE(host.Bind(ImGui::GetCurrentContext()));
                CHECK(draw().find("Focused control QA control") == std::string::npos);
                CHECK(draw().find("Inspect editor controls") != std::string::npos);
            }
        }
        view.Withdraw(nullptr);
        CHECK(Detail::CurrentEditorControlMetadata().status == (hosted ? Complete : NoFrame));
        CHECK(draw().find("Inspect editor controls") != std::string::npos);
    }

    TEST_CASE("Built-in panel text and primary button labels meet standard AA at rest, on hover and when pressed",
              "[editor][accessibility][contrast][headless][theme]") {
        Tests::HeadlessEditorGuiFixture fixture;
        Theme::RefreshThemeList();

        struct RestoreTheme {
            Theme::VisualPreferences initial{Theme::GetVisualPreferences()};

            ~RestoreTheme() {
                Theme::ApplyVisualPreferences(initial);
                Theme::SelectThemeByIndex(0);
            }
        } restore;

        SECTION("Standard palette") {
            Theme::ApplyVisualPreferences({});
        }
        SECTION("High contrast palette") {
            Theme::ApplyVisualPreferences({.highContrast = true});
        }

        std::size_t checked = 0;
        const auto &themes = Theme::GetThemeList();
        for (std::size_t index = 0; index < themes.size(); ++index) {
            if (!themes[index].isBuiltIn)
                continue;
            INFO(themes[index].name);
            Theme::SelectThemeByIndex(static_cast<int>(index));
            // Enabled combo rows and menu shortcuts use muted and dim text even on hover.
            for (const ImVec4 foreground : {Theme::Text(), Theme::Muted(), Theme::Dim()}) {
                CAPTURE(foreground.x, foreground.y, foreground.z);
                for (const ImVec4 background : {Theme::Bg0(), Theme::Bg1(), Theme::Bg2(), Theme::Bg3(), Theme::Hover()}) {
                    CAPTURE(background.x, background.y, background.z);
                    const auto result = EvaluateOpaqueContrastPair(foreground, background, Accessibility::ContrastTextSize::Standard);
                    REQUIRE(result.HasValue());
                    CAPTURE(result.Value().ratio);
                    CHECK(result.Value().meetsAA);
                }
            }
            for (const ImVec4 fill : {Theme::Accent(), Theme::AccentHover(), Theme::AccentActive()}) {
                CAPTURE(fill.x, fill.y, fill.z);
                const auto contrast = EvaluateOpaqueContrastPair(Theme::DarkText(), fill, Accessibility::ContrastTextSize::Standard);
                REQUIRE(contrast.HasValue());
                CAPTURE(contrast.Value().ratio);
                CHECK(contrast.Value().meetsAA);
            }
            const auto native =
                EvaluateOpaqueContrastPair(ImGui::GetStyleColorVec4(ImGuiCol_Text), ImGui::GetStyleColorVec4(ImGuiCol_WindowBg),
                                           Accessibility::ContrastTextSize::Standard);
            REQUIRE(native.HasValue());
            CHECK(native.Value().meetsAA);
            ++checked;
        }
        REQUIRE(checked >= 3);
    }

    TEST_CASE("Contrast view renders paired locales at narrow and wide bounds without a display",
              "[editor][accessibility][contrast][headless]") {
        Tests::HeadlessEditorGuiFixture fixture;
        LocalizationService localization{LocaleTag{"en-US"}};
        AccessibilityContrastView view;
        Detail::EditorControlMetadataCapture capture;
        REQUIRE(capture.Bind(ImGui::GetCurrentContext()));
        const auto root = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor";
        for (const char *locale : {"en-US", "tr-TR"})
            REQUIRE(localization.LoadCatalogFile(root / (std::string{locale} + ".json")));
        for (const char *locale : {"en-US", "tr-TR"}) {
            REQUIRE(localization.Prepare({locale}));
            REQUIRE(localization.ActivatePrepared());
            for (const float width : {220.0F, 640.0F}) {
                fixture.BeginFrame();
                ImGui::SetNextWindowSize({width, 700}, ImGuiCond_Always);
                ImGui::Begin("Contrast tool test");
                view.Draw(ImGui::GetContentRegionAvail(), {localization, fixture.Fonts()});
                ImGui::End();
                fixture.EndFrame();
                REQUIRE(ImGui::GetDrawData()->TotalVtxCount > 0);
                const auto frame = capture.Frame();
                REQUIRE(frame.status == Detail::EditorControlMetadataStatus::Complete);
                CHECK(frame.missingNames == 0);
                using enum Runtime::Ui::UiAccessibilityRole;
                const auto named = [&](const auto role, const char *key) {
                    const auto &label = localization.Get("editor", std::string{"workspace.accessibility_contrast."} + key);
                    REQUIRE_FALSE(label.empty());
                    return std::ranges::count_if(frame.controls, [&](const auto &control) {
                        return control.role == role && frame.Text(control.name) == label;
                    });
                };
                CHECK(named(List, "source_label") == 1);
                CHECK(named(List, "category_label") == 1);
                for (const auto *key : {"foreground", "background"}) {
                    CHECK(named(Button, key) == 1);
                    CHECK(named(TextField, key) == 1);
                }
            }
        }
    }
}  // namespace Horo::Editor
