#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Foundation/JobSystem.h"
#include "helpers/editor_ui/HeadlessImGuiFixture.h"
#include "support/OwnedTestDirectory.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace {
    class ScopedThemeDirectory {
    public:
        ScopedThemeDirectory()
            : path_{std::filesystem::temp_directory_path() /
                    ("horo theme tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))} {
            std::filesystem::create_directories(path_);
        }

        ~ScopedThemeDirectory() {
            std::error_code ignored;
            std::filesystem::remove_all(path_, ignored);
        }

        [[nodiscard]] const std::filesystem::path &Path() const noexcept {
            return path_;
        }

        void Write(std::string_view name, std::string_view contents) const {
            std::ofstream stream{path_ / name};
            stream << contents;
        }

    private:
        std::filesystem::path path_;
    };
}  // namespace

TEST_CASE("Explicit Theme Roots Accept Unicode And Commented Resources But Reject Hostile JSON", "[unit][editor][gui][theme]") {
    using namespace Horo::Editor;
    Horo::Editor::Tests::HeadlessEditorGuiFixture imgui;
    Horo::Tests::OwnedTestDirectory directory{"theme unicode"};
    const auto root = directory.Path() / std::filesystem::path{u8"Türkçe temalar"};
    REQUIRE(std::filesystem::create_directory(root));
    const auto path = root / std::filesystem::path{u8"Özel.json"};
    const auto encodedRoot = root.u8string();
    const auto encodedPath = path.u8string();
    const std::string rootText{encodedRoot.begin(), encodedRoot.end()};
    const std::string pathText{encodedPath.begin(), encodedPath.end()};
    const auto write = [&](const std::string_view document) {
        std::ofstream stream{path, std::ios::binary | std::ios::trunc};
        stream << document;
        REQUIRE(stream.good());
    };
    write(R"({/* supported resource comment */ "colors":{"WindowBg":"#112233"}})");
    Theme::RefreshThemeList(nullptr, rootText.c_str());
    REQUIRE(Theme::GetThemeList().size() == 4);
    Theme::ThemeEntry candidate;
    REQUIRE(Theme::LoadThemeFromJson(pathText.c_str(), candidate));
    CHECK(candidate.name == std::string{"\xc3\x96zel"});
    const auto originalColors = candidate.colors;
    write(R"({"colors":{"WindowBg":"#112233","WindowBg":"#445566"}})");
    CHECK_FALSE(Theme::LoadThemeFromJson(pathText.c_str(), candidate));
    CHECK(candidate.colors.size() == originalColors.size());
    write(std::string{"{\"ignored\":"} + std::string(32, '[') + "0" + std::string(32, ']') + "}");
    CHECK_FALSE(Theme::LoadThemeFromJson(pathText.c_str(), candidate));
    Theme::RefreshThemeList();
    CHECK(Theme::GetThemeList().size() == 3);
    Theme::SelectThemeByIndex(0);
}

TEST_CASE("Theme candidates are fenced to the selected source and bounded before parsing", "[unit][editor][gui][theme][reload]") {
    using namespace Horo::Editor;
    Horo::Editor::Tests::HeadlessEditorGuiFixture imgui;
    ScopedThemeDirectory directory;
    directory.Write("theme.json", R"({"colors":{"WindowBg":"#112233"}})");
    Theme::RefreshThemeList(directory.Path().string().c_str());
    const int custom = static_cast<int>(Theme::GetThemeList().size() - 1U);
    Theme::ThemeEntry candidate;
    REQUIRE(Theme::LoadThemeFromJson((directory.Path() / "theme.json").string().c_str(), candidate));
    Theme::SelectThemeByIndex(0);
    CHECK_FALSE(Theme::ApplyReloadedTheme(candidate));
    Theme::SelectThemeByIndex(custom);
    REQUIRE(Theme::ApplyReloadedTheme(candidate));
    CHECK(Theme::Bg0().x == 17.0F / 255.0F);
    directory.Write("theme.json", std::string(256U * 1024U + 1U, ' '));
    CHECK_FALSE(Theme::LoadThemeFromJson((directory.Path() / "theme.json").string().c_str(), candidate));
    CHECK(Theme::Bg0().x == 17.0F / 255.0F);
}

TEST_CASE("Visual accessibility stays active across theme reload and restores both authored palettes", "[unit][editor][gui][theme]") {
    using namespace Horo::Editor;
    Tests::HeadlessEditorGuiFixture imgui;
    const Horo::Tests::OwnedTestDirectory directory{"theme accessibility"};
    const auto path = directory.Path() / "theme.json";
    const auto write = [&path](std::string_view contents) {
        std::ofstream stream{path, std::ios::binary | std::ios::trunc};
        stream << contents;
        REQUIRE(stream.good());
    };
    write(R"({"colors":{"WindowBg":"#112233","Text":"#999999"}})");
    Theme::Apply(ImGui::GetStyle(), nullptr, directory.Path().string().c_str());
    Theme::SelectThemeByIndex(static_cast<int>(Theme::GetThemeList().size() - 1U));
    const auto &style = ImGui::GetStyle();
    REQUIRE(Theme::Bg0().x == 17.0F / 255.0F);
    Theme::ApplyVisualPreferences({.highContrast = true, .reduceMotion = true, .suppressFlash = true});
    CHECK(Theme::GetVisualPreferences().suppressFlash);
    CHECK(Theme::GetActiveTokens().motion.reduceMotion);
    CHECK(Theme::Bg0().x == 0.0F);
    CHECK(Theme::Text().x == 1.0F);
    CHECK(style.Colors[ImGuiCol_WindowBg].x == Theme::Bg0().x);
    CHECK(style.Colors[ImGuiCol_Text].x == Theme::Text().x);
    CHECK(style.Colors[ImGuiCol_TextDisabled].x < style.Colors[ImGuiCol_Text].x);
    CHECK(style.Colors[ImGuiCol_ButtonActive].z > style.Colors[ImGuiCol_Button].z);

    write(R"({"colors":{"WindowBg":"#773355","Text":"#AABBCC"}})");
    Theme::ThemeEntry candidate;
    REQUIRE(Theme::LoadThemeFromJson(path.string().c_str(), candidate));
    REQUIRE(Theme::ApplyReloadedTheme(std::move(candidate)));
    CHECK(Theme::Bg0().x == 0.0F);
    CHECK(style.Colors[ImGuiCol_WindowBg].x == 0.0F);

    Theme::ApplyVisualPreferences({});
    CHECK_FALSE(Theme::GetActiveTokens().motion.reduceMotion);
    CHECK(Theme::Bg0().x == 119.0F / 255.0F);
    CHECK(style.Colors[ImGuiCol_WindowBg].x == Theme::Bg0().x);
    CHECK(style.Colors[ImGuiCol_Text].x == 170.0F / 255.0F);
}

TEST_CASE("High contrast overrides invisible links and plots only while enabled", "[unit][editor][gui][theme]") {
    using namespace Horo::Editor;
    Tests::HeadlessEditorGuiFixture imgui;
    const Horo::Tests::OwnedTestDirectory directory{"theme plot contrast"};
    auto &style = ImGui::GetStyle();
    Theme::Apply(style, nullptr, directory.Path().string().c_str());
    Theme::ApplyVisualPreferences({});
    constexpr ImGuiCol roles[]{ImGuiCol_TextLink, ImGuiCol_PlotLines, ImGuiCol_PlotHistogram, ImGuiCol_PlotLinesHovered,
                               ImGuiCol_PlotHistogramHovered};
    for (const auto role : roles)
        style.Colors[role] = {0, 0, 0, 0};
    Theme::ApplyVisualPreferences({.highContrast = true});
    for (const auto role : roles) {
        CHECK(style.Colors[role].w == 1.0F);
        CHECK(style.Colors[role].x == 1.0F);
    }
    CHECK(style.Colors[ImGuiCol_PlotLinesHovered].z != style.Colors[ImGuiCol_PlotLines].z);
    Theme::ApplyVisualPreferences({});
    for (const auto role : roles)
        CHECK(style.Colors[role].w == 0.0F);
}

TEST_CASE("Token-only editor themes restore the packaged palette after high contrast", "[unit][editor][gui][theme][reload]") {
    using namespace Horo::Editor;
    Tests::HeadlessEditorGuiFixture imgui;
    ScopedThemeDirectory directory;
    constexpr auto typography = R"({"tokens":{"typography":{"body":22},"radii":{"control":4}}})";
    const bool reload = GENERATE(true, false);
    directory.Write("theme.json", reload ? R"({"colors":{"WindowBg":"#112233","Text":"#223344"}})" : typography);
    auto &style = ImGui::GetStyle();
    Theme::Apply(style, nullptr, directory.Path().string().c_str());
    const auto background = style.Colors[ImGuiCol_WindowBg];
    const auto text = style.Colors[ImGuiCol_Text];
    const auto defaults = Theme::GetActiveTokens().colors;
    const auto padding = style.FramePadding.x;
    const auto custom = static_cast<int>(Theme::GetThemeList().size() - 1);
    Theme::SelectThemeByIndex(reload ? custom : 2);
    Theme::ApplyUiScale(100, 1.0F, 1.5F);
    Theme::ApplyVisualPreferences({.highContrast = true, .reduceMotion = true});
    if (reload) {
        directory.Write("theme.json", typography);
        Theme::ThemeEntry candidate;
        REQUIRE(Theme::LoadThemeFromJson((directory.Path() / "theme.json").string().c_str(), candidate));
        REQUIRE(Theme::ApplyReloadedTheme(std::move(candidate)));
    } else {
        Theme::SelectThemeByIndex(custom);
    }
    CHECK(Theme::GetActiveThemeIndex() == custom);
    CHECK(Theme::Bg0().x == 0.0F);
    CHECK(style.Colors[ImGuiCol_Text].x == 1.0F);
    CHECK(Theme::GetActiveTokens().motion.reduceMotion);
    CHECK(Theme::TextPx::Body() == 33.0F);
    CHECK(style.FrameRounding == 6.0F);

    Theme::ApplyVisualPreferences({});
    CHECK(style.Colors[ImGuiCol_WindowBg].x == background.x);
    CHECK(style.Colors[ImGuiCol_Text].x == text.x);
    CHECK(Theme::Bg0().x == defaults.surfaceRoot.x);
    CHECK(Theme::Text().x == defaults.textPrimary.x);
    CHECK(Theme::Muted().x == defaults.textMuted.x);
    CHECK(Theme::TextPx::Body() == 33.0F);
    CHECK(style.FramePadding.x == padding * 1.5F);
}

TEST_CASE("Editor scale follows logical DPI without rescaling the framebuffer or compounding theme metrics", "[unit][editor][gui][theme]") {
    using namespace Horo::Editor;
    Tests::HeadlessEditorGuiFixture imgui;
    auto &style = ImGui::GetStyle();
    auto &io = ImGui::GetIO();
    Theme::Apply(style);
    io.DisplayFramebufferScale = {2.0F, 2.0F};
    const float originalPadding = style.FramePadding.x;
    const float originalCursorScale = style.MouseCursorScale;
    const float originalLabel = Theme::TextPx::Label();
    Theme::ApplyUiScale(125, 1.2F);
    CHECK(Theme::GetActiveTokens().sizes.uiScale == 1.5F);
    CHECK(Theme::TextPx::Label() == originalLabel * 1.5F);
    CHECK(style.FramePadding.x == originalPadding * 1.5F);
    CHECK(style.MouseCursorScale == originalCursorScale * 1.5F);
    CHECK(io.DisplayFramebufferScale.x == 2.0F);
    Theme::SelectThemeByIndex(2);
    CHECK(style.FramePadding.x == originalPadding * 1.5F);
    CHECK(style.MouseCursorScale == originalCursorScale * 1.5F);

    imgui.BeginFrame();
    ImGui::Begin("scaled typography", nullptr, ImGuiWindowFlags_NoSavedSettings);
    {
        const Theme::ScopedTextStyle text{imgui.Fonts().sans, Theme::TextPx::Label(), Theme::FontPx::Sans};
        CHECK(ImGui::GetFontSize() == Theme::TextPx::Label());
        {
            const Theme::ScopedTextStyle title{imgui.Fonts().sans, Theme::TextPx::Title(), Theme::FontPx::Sans};
            CHECK(ImGui::GetFontSize() == Theme::TextPx::Title());
        }
        CHECK(ImGui::GetFontSize() == Theme::TextPx::Label());
    }
    ImGui::End();
    imgui.EndFrame();

    Theme::ApplyUiScale(75, 1.0F);
    CHECK(Theme::GetActiveTokens().sizes.uiScale == 0.75F);
    CHECK(Theme::TextPx::Label() == 16.0F);
    CHECK(io.FontDefault->FontSize * io.FontGlobalScale == 16.0F);
    CHECK(style.MouseCursorScale == originalCursorScale * 0.75F);
    Theme::ApplyUiScale(100, 1.0F);
    CHECK(style.FramePadding.x == originalPadding);
    CHECK(style.MouseCursorScale == originalCursorScale);
    CHECK(Theme::TextPx::Label() == originalLabel);
}

TEST_CASE("Editor accessibility restores the original context after another theme is active", "[unit][editor][gui][theme]") {
    using namespace Horo::Editor;
    Tests::HeadlessEditorGuiFixture imgui;
    auto *const original = ImGui::GetCurrentContext();
    auto &style = ImGui::GetStyle();
    Theme::Apply(style);
    Theme::SelectThemeByIndex(2);
    const auto background = style.Colors[ImGuiCol_WindowBg].x;
    Theme::ApplyVisualPreferences({.highContrast = true, .reduceMotion = true});
    Theme::ApplyUiScale(150, 1.0F);
    const auto padding = style.FramePadding.x;

    auto *const other = ImGui::CreateContext();
    ImGui::SetCurrentContext(other);
    CHECK(Theme::GetActiveTokens().sizes.uiScale == 1.0F);
    Theme::Apply(ImGui::GetStyle());
    Theme::ApplyUiScale(75, 1.0F);
    ImGui::SetCurrentContext(original);
    CHECK(Theme::GetActiveTokens().sizes.uiScale == 1.5F);
    CHECK(Theme::GetActiveThemeIndex() == 2);
    CHECK(Theme::GetVisualPreferences().highContrast);
    CHECK(Theme::GetActiveTokens().motion.reduceMotion);
    ImGui::DestroyContext(other);
    Theme::ApplyVisualPreferences({});
    Theme::ApplyUiScale(150, 1.0F);
    CHECK(style.FramePadding.x == padding);
    CHECK(style.Colors[ImGuiCol_WindowBg].x == background);
    CHECK(Theme::Bg0().x == background);
}

TEST_CASE("Editor accessibility reapplies the typography floor when only the default font changes", "[unit][editor][gui][theme]") {
    using namespace Horo::Editor;
    Tests::HeadlessEditorGuiFixture imgui;
    auto &io = ImGui::GetIO();
    io.Fonts->Clear();
    ImFontConfig config;
    config.SizePixels = 24.0F;
    auto *const large = io.Fonts->AddFontDefault(&config);
    config.SizePixels = 13.0F;
    auto *const small = io.Fonts->AddFontDefault(&config);
    REQUIRE(io.Fonts->Build());
    io.FontDefault = large;
    Theme::Apply(ImGui::GetStyle());
    Theme::ApplyUiScale(75, 1.0F);
    const auto padding = ImGui::GetStyle().FramePadding.x;
    CHECK(large->FontSize * io.FontGlobalScale == 18.0F);
    io.FontDefault = small;
    Theme::ApplyUiScale(75, 1.0F);
    CHECK(small->FontSize * io.FontGlobalScale == 16.0F);
    io.FontDefault = large;
    Theme::ApplyUiScale(75, 1.0F);
    CHECK(large->FontSize * io.FontGlobalScale == 18.0F);
    CHECK(ImGui::GetStyle().FramePadding.x == padding);
}

TEST_CASE("Startup typography uses the configured font size before the atlas is built", "[unit][editor][gui][theme]") {
    using namespace Horo::Editor;
    Tests::HeadlessEditorGuiFixture imgui;
    auto &io = ImGui::GetIO();
    io.Fonts->Clear();
    ImFontConfig config;
    config.SizePixels = GENERATE(13.0F, Theme::FontPx::Sans, 24.0F);
    io.FontDefault = io.Fonts->AddFontDefault(&config);
    REQUIRE(io.FontDefault->FontSize == 0.0F);

    Theme::Apply(ImGui::GetStyle());
    Theme::ApplyUiScale(GENERATE(75, 100, 150), 1.0F);
    const float expectedSize = std::max(16.0F, config.SizePixels * Theme::GetActiveTokens().sizes.uiScale);
    CHECK(config.SizePixels * io.FontGlobalScale == expectedSize);
    REQUIRE(io.Fonts->Build());

    imgui.BeginFrame();
    ImGui::Begin("startup typography", nullptr, ImGuiWindowFlags_NoSavedSettings);
    CHECK(ImGui::GetFontSize() == expectedSize);
    ImGui::BeginChild("viewport");
    CHECK(ImGui::GetFontSize() == expectedSize);
    ImGui::BeginTooltip();
    CHECK(ImGui::GetFontSize() == expectedSize);
    ImGui::EndTooltip();
    ImGui::EndChild();
    ImGui::End();
    imgui.EndFrame();
}

TEST_CASE("Global visual scale follows editor display transitions in native style and design tokens", "[unit][editor][gui][theme]") {
    using namespace Horo::Editor;
    Tests::HeadlessEditorGuiFixture imgui;
    auto &style = ImGui::GetStyle();
    auto &io = ImGui::GetIO();
    Theme::Apply(style);
    Theme::ApplyUiScale(100, 1.0F, 1.0F);
    const auto basePadding = style.FramePadding.x;
    const auto baseText = Theme::TextPx::Label();

    io.DisplayFramebufferScale = {2.0F, 2.0F};
    Theme::ApplyUiScale(125, 1.0F, 2.0F);
    REQUIRE(Theme::GetActiveTokens().sizes.uiScale == 2.5F);
    CHECK(style.FramePadding.x == basePadding * 2.5F);
    CHECK(Theme::TextPx::Label() == baseText * 2.5F);

    Theme::ApplyUiScale(125, 1.5F, 2.0F);
    REQUIRE(Theme::GetActiveTokens().sizes.uiScale == 3.0F);
    CHECK(style.FramePadding.x == basePadding * 3.0F);
    CHECK(io.DisplayFramebufferScale.x == 2.0F);

    Theme::ApplyUiScale(75, 1.0F, 0.5F);
    REQUIRE(Theme::GetActiveTokens().sizes.uiScale == 0.5F);
    CHECK(style.FramePadding.x == basePadding * 0.5F);
    CHECK(Theme::TextPx::Label() == 16.0F);
    Theme::ApplyUiScale(100, 1.0F, 0.0F);
    CHECK(Theme::GetActiveTokens().sizes.uiScale == 0.5F);
    Theme::ApplyUiScale(100, 1.0F, 1.0F);
}

TEST_CASE("Theme watcher publishes valid replacements and retains the last good theme after invalid saves",
          "[unit][editor][gui][theme][reload]") {
    using namespace Horo;
    using namespace Horo::Editor;
    Horo::Editor::Tests::HeadlessEditorGuiFixture imgui;
    ScopedThemeDirectory directory;
    const auto path = directory.Path() / "theme.json";
    directory.Write("theme.json", R"({"colors":{"WindowBg":"#112233"}})");
    Theme::RefreshThemeList(directory.Path().string().c_str());
    Theme::SelectThemeByIndex(static_cast<int>(Theme::GetThemeList().size() - 1U));
    JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
    EditorDataBus events;
    int reloads{};
    const auto subscription = events.Subscribe<Theme::ThemeReloadedEvent>([&](const auto &) {
        ++reloads;
    });
    Theme::LiveReload watcher{jobs, events};
    const auto pumpUntil = [&](const auto &ready) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
        while (!ready() && std::chrono::steady_clock::now() < deadline) {
            watcher.Update(0.5);
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        REQUIRE(ready());
    };
    pumpUntil([&] {
        return reloads == 1;
    });
    directory.Write("theme.json", "{invalid");
    for (int attempt = 0; attempt < 30; ++attempt) {
        watcher.Update(0.5);
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    CHECK(reloads == 1);
    CHECK(Theme::Bg0().x == 17.0F / 255.0F);
    directory.Write("theme.json", R"({"colors":{"WindowBg":"#445566"},"tokens":{"radii":{"control":9},"layoutSizes":{"modalWidth":820}}})");
    pumpUntil([&] {
        return reloads == 2;
    });
    CHECK(Theme::Bg0().x == 68.0F / 255.0F);
    CHECK(ImGui::GetStyle().FrameRounding == 9.0F);
    CHECK(Theme::GetActiveTokens().sizes.modalWidth == 820.0F);
    std::filesystem::remove(path);
    for (int attempt = 0; attempt < 20; ++attempt) {
        watcher.Update(0.5);
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    CHECK(reloads == 2);
    directory.Write("theme.json", R"({"colors":{"WindowBg":"#778899"}})");
    pumpUntil([&] {
        return reloads == 3;
    });
    CHECK(Theme::Bg0().x == 119.0F / 255.0F);
    Theme::SelectThemeByIndex(0);
    watcher.Update(0.5);
    CHECK(Theme::GetActiveThemeIndex() == 0);
    CHECK(ImGui::GetStyle().FrameRounding == Theme::GetActiveTokens().radii.control);
    watcher.Shutdown();
    watcher.Shutdown();
}

TEST_CASE("Switching to a built-in theme fences a pending background candidate", "[unit][editor][gui][theme][reload]") {
    using namespace Horo;
    using namespace Horo::Editor;
    Horo::Editor::Tests::HeadlessEditorGuiFixture imgui;
    ScopedThemeDirectory directory;
    directory.Write("theme.json", R"({"colors":{"WindowBg":"#112233"}})");
    Theme::RefreshThemeList(directory.Path().string().c_str());
    Theme::SelectThemeByIndex(static_cast<int>(Theme::GetThemeList().size() - 1U));
    JobSystem jobs{JobSystemConfig{.workerCount = 1, .ioWorkerCount = 1}};
    EditorDataBus events;
    int reloads{};
    const auto subscription = events.Subscribe<Theme::ThemeReloadedEvent>([&](const auto &) {
        ++reloads;
    });
    Theme::LiveReload watcher{jobs, events};
    watcher.Update(0.5);
    Theme::SelectThemeByIndex(0);
    watcher.Update(0.5);
    watcher.Shutdown();
    CHECK(reloads == 0);
    CHECK(Theme::GetActiveThemeIndex() == 0);
}

TEST_CASE("Built-in themes update active style and design tokens", "[unit][editor][gui][theme]") {
    using namespace Horo::Editor;

    Horo::Editor::Tests::HeadlessEditorGuiFixture imgui;
    Theme::RefreshThemeList();
    REQUIRE(Theme::GetThemeList().size() >= 3);

    Theme::SelectThemeByIndex(0);
    REQUIRE(Theme::GetActiveThemeIndex() == 0);
    const ImVec4 darkSurface = Theme::GetActiveTokens().colors.surfaceRoot;

    Theme::SelectThemeByIndex(1);
    REQUIRE(Theme::GetActiveThemeIndex() == 1);
    REQUIRE(Theme::GetActiveTokens().colors.surfaceRoot.x != darkSurface.x);

    Theme::SelectThemeByIndex(2);
    REQUIRE(Theme::GetActiveThemeIndex() == 2);
    REQUIRE(Theme::GetActiveTokens().colors.textPrimary.x < 0.2F);

    Theme::SelectThemeByIndex(-1);
    Theme::SelectThemeByIndex(1000);
    REQUIRE(Theme::GetActiveThemeIndex() == 2);

    for (const Theme::Preset preset : {Theme::Preset::HoroDark, Theme::Preset::Midnight, Theme::Preset::Light}) {
        Theme::SetThemePreset(preset);
        Theme::ApplyCurrentTheme();
        REQUIRE(Theme::GetThemePreset() == preset);
        const ImVec4 toolbar = Theme::BottomDockToolbarSurface();
        const ImVec4 content = Theme::BottomDockContentSurface();
        REQUIRE((toolbar.x != content.x || toolbar.y != content.y || toolbar.z != content.z));
    }
    Theme::SetUiScalePercent(150);
    REQUIRE(Theme::GetThemePreset() == Theme::Preset::Light);
}

TEST_CASE("Custom theme parsing accepts supported colors and token overrides", "[unit][editor][gui][theme]") {
    using namespace Horo::Editor;

    const auto defaults = DesignSystem::DefaultDesignTokens();
    REQUIRE(defaults.typography.sansBase == 17.0F);
    REQUIRE(defaults.typography.sansCompactBase == 16.0F);
    REQUIRE(defaults.typography.caption == 16.0F);
    REQUIRE(defaults.typography.label == 17.0F);
    REQUIRE(Theme::FontPx::SansCompact == 16.0F);
    REQUIRE(Theme::FontPx::Icon == 20.0F);

    Horo::Editor::Tests::HeadlessEditorGuiFixture imgui;
    ScopedThemeDirectory directory;
    directory.Write("custom.json", R"({
        "name": "Ocean",
        "colors": {
            "WindowBg": "#102030",
            "ChildBg": [0.1, 0.2, 0.3],
            "Text": [0.9, 0.8, 0.7, 1.0],
            "Ignored": "invalid"
        },
        "tokens": {
            "typography": {
                "sansBase": 16.0,
                "sansCompactBase": 14.0,
                "sansEmphasisBase": 17.0,
                "caption": 9.0,
                "label": 15.0,
                "body": 17.0,
                "cardTitle": 18.0,
                "title": 19.0,
                "heading": 23.0,
                "display": 30.0
            },
            "motion": {"focus": 0.75, "reduceMotion": true, "slow": -1},
            "radii": {"control": 3.0, "card": 7.0, "modal": 11.0},
            "layoutSpacing": {"propertyRowGap": 10.0},
            "styleSpacing": {"xs": 2.0, "s": 4.0, "m": 8.0, "l": 12.0, "xl": 20.0},
            "componentSizes": {"m": {"fontSize": 8.0, "height": 34.0, "paddingX": 10.0, "paddingY": 5.0, "iconSize": 18.0}}
        }
    })");
    directory.Write("invalid.json", "{not-json");

    Theme::ThemeEntry custom;
    REQUIRE(Theme::LoadThemeFromJson((directory.Path() / "custom.json").string().c_str(), custom));
    REQUIRE(custom.name == "Ocean");
    REQUIRE_FALSE(custom.isBuiltIn);
    REQUIRE(custom.colors.contains("WindowBg"));
    REQUIRE(custom.designTokens.typography.sansBase == 16.0F);
    REQUIRE(custom.designTokens.typography.sansCompactBase == 16.0F);
    REQUIRE(custom.designTokens.typography.caption == 16.0F);
    REQUIRE(custom.designTokens.typography.label == 16.0F);
    REQUIRE(custom.designTokens.typography.body == 17.0F);
    REQUIRE(custom.designTokens.typography.cardTitle == 18.0F);
    REQUIRE(custom.designTokens.typography.title == 19.0F);
    REQUIRE(custom.designTokens.typography.heading == 23.0F);
    REQUIRE(custom.designTokens.typography.display == 30.0F);
    REQUIRE(Horo::Editor::DesignSystem::MetricsFor(custom.designTokens, Horo::Editor::DesignSystem::ComponentSize::Medium).fontSize ==
            16.0F);
    REQUIRE(custom.designTokens.motion.focus == 0.75F);
    REQUIRE(custom.designTokens.motion.reduceMotion);
    REQUIRE(custom.designTokens.motion.slow == defaults.motion.slow);
    REQUIRE(custom.designTokens.radii.modal == 11.0F);
    REQUIRE(custom.designTokens.spacing.propertyRowGap == 10.0F);

    Theme::ThemeEntry invalid;
    REQUIRE_FALSE(Theme::LoadThemeFromJson((directory.Path() / "invalid.json").string().c_str(), invalid));
    REQUIRE_FALSE(Theme::LoadThemeFromJson((directory.Path() / "missing.json").string().c_str(), invalid));

    Theme::RefreshThemeList(directory.Path().string().c_str());
    REQUIRE(Theme::GetThemeList().size() >= 4);
    Theme::SelectThemeByIndex(static_cast<int>(Theme::GetThemeList().size() - 1));
    REQUIRE_FALSE(Theme::GetThemeList().back().isBuiltIn);
    REQUIRE(Theme::GetActiveTokens().typography.sansBase == 16.0F);
}

TEST_CASE("Custom source roles inherit the palette and reject malformed overrides", "[unit][editor][gui][theme][source]") {
    using namespace Horo::Editor;
    Horo::Editor::Tests::HeadlessEditorGuiFixture imgui;
    ScopedThemeDirectory directory;
    directory.Write("syntax.json", R"({"name":"Source", "tokens":{"sourceSyntax":{
        "text":"#eeeeee", "keyword":"#aabbcc", "type":"#112233", "string":"#ddeeff",
        "number":"#445566", "comment":"#778899", "directive":123, "property":"#12345g"
    }}})");
    Theme::ThemeEntry entry;
    REQUIRE(Theme::LoadThemeFromJson((directory.Path() / "syntax.json").string().c_str(), entry));
    const auto &syntax = entry.designTokens.sourceSyntax;
    REQUIRE(syntax.text.has_value());
    REQUIRE(syntax.keyword.has_value());
    REQUIRE(syntax.type.has_value());
    REQUIRE(syntax.string.has_value());
    REQUIRE(syntax.number.has_value());
    REQUIRE(syntax.comment.has_value());
    REQUIRE_FALSE(syntax.directive.has_value());
    REQUIRE_FALSE(syntax.property.has_value());
    REQUIRE(syntax.keyword->x == 170.0F / 255.0F);
    Theme::RefreshThemeList(directory.Path().string().c_str());
    Theme::SelectThemeByIndex(static_cast<int>(Theme::GetThemeList().size() - 1));
    REQUIRE(Theme::GetActiveTokens().sourceSyntax.keyword.has_value());
    REQUIRE(Theme::GetActiveTokens().sourceSyntax.keyword->x == syntax.keyword->x);
    Theme::SelectThemeByIndex(0);
    REQUIRE_FALSE(Theme::GetActiveTokens().sourceSyntax.keyword.has_value());
}

TEST_CASE("Native typography honors the effective atlas default and font multiplier", "[unit][editor][gui][theme][accessibility]") {
    using namespace Horo::Editor;
    Tests::HeadlessEditorGuiFixture imgui;
    auto &io = ImGui::GetIO();
    auto *const font = io.Fonts->Fonts.front();
    REQUIRE(font->FontSize == 13.0F);
    io.FontDefault = GENERATE(true, false) ? font : nullptr;
    Theme::Apply(ImGui::GetStyle());
    const auto padding = ImGui::GetStyle().FramePadding.x;
    for (const float multiplier : {1.0F, 0.5F, 2.0F, 1.0F}) {
        font->Scale = multiplier;
        Theme::ApplyUiScale(100, 1.0F);
        imgui.BeginFrame();
        ImGui::Begin("Effective typography", nullptr, ImGuiWindowFlags_NoSavedSettings);
        CHECK(ImGui::GetFontSize() == std::max(16.0F, font->FontSize * multiplier));
        CHECK(ImGui::GetStyle().FramePadding.x == padding);
        ImGui::End();
        imgui.EndFrame();
    }
}
