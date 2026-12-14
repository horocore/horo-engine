#include "Horo/Editor/EditorUiLayout.h"
#include "Horo/Foundation/Paths.h"
#include "editor/modals/gameplay_behavior/GameplayBehaviorFilenameModal.h"
#include "editor/widgets/controls/EditorUiFormRows.h"
#include "helpers/editor_ui/ComponentImGuiFixture.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"
#include "support/OwnedTestDirectory.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <filesystem>
#include <imgui_internal.h>
#include <string>
#include <string_view>

namespace {
    /** @brief Uses product labels instead of missing-message placeholders for interaction geometry. */
    void UseBehaviorLocale(Horo::Editor::Tests::EditorGuiContextFixture &gui, const std::string_view locale) {
        REQUIRE(gui.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" /
                                                 (std::string{locale} + ".json")));
        REQUIRE(gui.localization.Prepare(Horo::Editor::LocaleTag{std::string{locale}}));
        REQUIRE(gui.localization.ActivatePrepared());
    }

    /** @brief Serializes the expected picker path as UTF-8 test text. */
    std::string Utf8Path(const std::filesystem::path &path) {
        const auto encoded = path.u8string();
        return {encoded.begin(), encoded.end()};
    }

    /** @brief Finds a rendered modal child without depending on ImGui's generated child-window suffix. */
    ImGuiWindow *FindModalChild(const std::string_view id) {
        for (ImGuiWindow *window : ImGui::GetCurrentContext()->Windows) {
            if (std::string_view{window->Name}.find(id) != std::string_view::npos)
                return window;
        }
        return nullptr;
    }
}  // namespace

TEST_CASE("Shared suffix row keeps the text field and suffix within wide and narrow bounds", "[unit][editor][gui][behavior]") {
    using namespace Horo::Editor;
    Tests::ImGuiTestContext gui{{640, 480}};
    const float hostWidth = GENERATE(52.0F, 140.0F, 280.0F);
    std::string name = "Behavior";
    ImVec2 origin{};
    float contentRight = 0.0F;
    const auto draw = [&] {
        ImGui::SetNextWindowSize({540.0F, 360.0F}, ImGuiCond_Always);
        ImGui::Begin("Suffix row test");
        {
            const Ui::ScopedContentRegion host({.id = "suffix_host", .size = {hostWidth, 190.0F}});
            origin = ImGui::GetCursorScreenPos();
            contentRight = origin.x + ImGui::GetContentRegionAvail().x;
            static_cast<void>(
                Ui::InputTextWithSuffix({.id = "##name", .suffixId = "suffix_test_label", .suffix = ".horoasset"}, name, 64, gui.fonts));
        }
        ImGui::End();
    };
    Tests::RenderImGuiFrame(draw);
    Tests::RenderImGuiFrame(draw);

    const auto *suffix = FindModalChild("suffix_test_label");
    REQUIRE(suffix != nullptr);
    CHECK(suffix->Pos.x + suffix->Size.x <= contentRight + 1.0F);
    if (hostWidth < 200.0F) {
        CHECK(suffix->Pos.x == Catch::Approx(origin.x));
        CHECK(suffix->Pos.y > origin.y);
    } else {
        CHECK(suffix->Pos.x > origin.x);
        CHECK(suffix->Pos.y == Catch::Approx(origin.y));
    }
    if (hostWidth == 52.0F)
        CHECK(suffix->ContentSize.y > Theme::TextPx::Body());
}

TEST_CASE("Shared read-only field keeps its action usable in wide and stacked layouts", "[unit][editor][gui][behavior]") {
    using namespace Horo::Editor;
    Tests::ImGuiTestContext gui{{640, 480}};
    const bool narrow = GENERATE(false, true);
    const bool enabled = GENERATE(false, true);
    const float hostWidth = narrow ? 125.0F : 280.0F;
    int clicks = 0;
    const auto draw = [&] {
        ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({540.0F, 360.0F}, ImGuiCond_Always);
        ImGui::Begin("Action row test");
        {
            const Ui::ScopedContentRegion host({.id = "action_host", .size = {hostWidth, 190.0F}});
            if (Ui::ReadOnlyTextWithAction({.id = "action_test_path",
                                            .text = "assets / scripts",
                                            .actionLabel = "Browse##action",
                                            .actionEnabled = enabled},
                                           gui.fonts))
                ++clicks;
        }
        ImGui::End();
    };
    Tests::RenderImGuiFrame(draw);
    Tests::RenderImGuiFrame(draw);

    const auto *path = FindModalChild("action_test_path");
    REQUIRE(path != nullptr);
    const auto &metrics = DesignSystem::MetricsFor(Theme::GetActiveTokens(), Ui::ComponentSize::Medium);
    const float x = narrow ? path->Pos.x : path->Pos.x + path->Size.x + Ui::ScaledLayoutValue(10.0F);
    const float y = narrow ? path->Pos.y + path->Size.y + ImGui::GetStyle().ItemSpacing.y : path->Pos.y;
    gui.io->AddMousePosEvent(x + 6.0F, y + metrics.minimumHeight * 0.5F);
    gui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    Tests::RenderImGuiFrame(draw);
    gui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    Tests::RenderImGuiFrame(draw);
    CHECK(clicks == (enabled ? 1 : 0));
}

TEST_CASE("Shared end-aligned button stays within the available footer width", "[unit][editor][gui][behavior]") {
    using namespace Horo::Editor;
    Tests::ImGuiTestContext gui{{640, 480}};
    const float hostWidth = GENERATE(80.0F, 360.0F);
    const auto draw = [&] {
        ImGui::SetNextWindowSize({540.0F, 360.0F}, ImGuiCond_Always);
        ImGui::Begin("Action alignment test");
        {
            const Ui::ScopedContentRegion host({.id = "alignment_host", .size = {hostWidth, 120.0F}});
            const float left = ImGui::GetCursorScreenPos().x;
            const float right = left + ImGui::GetContentRegionAvail().x;
            static_cast<void>(Ui::EndAlignedButton({.label = "Create gameplay behavior", .font = gui.fonts.sans}));
            CHECK(ImGui::GetItemRectMin().x >= left - 1.0F);
            CHECK(ImGui::GetItemRectMax().x == Catch::Approx(right).margin(1.0F));
            if (hostWidth == 360.0F)
                CHECK(ImGui::GetItemRectMin().x > left);
        }
        ImGui::End();
    };
    Tests::RenderImGuiFrame(draw);
    Tests::RenderImGuiFrame(draw);
}

TEST_CASE("Behavior folder picker starts at its destination or project root without changing cancelled requests",
          "[unit][editor][gui][behavior]") {
    using namespace Horo::Editor;
    const bool destinationExists = GENERATE(true, false);
    Horo::Tests::OwnedTestDirectory owned{"behavior-picker"};
    const auto project = owned.Path() / std::filesystem::path{u8"\u00e7al\u0131\u015fma \u56fe"};
    std::filesystem::create_directories(project / "assets");
    const auto destination = project / (destinationExists ? "assets" : "missing-behavior-picker-directory");
    Tests::EditorGuiContextFixture gui;
    UseBehaviorLocale(gui, "en-US");
    unsigned browsed{};
    GameplayBehaviorFilenameModal modal{gui.context,
                                        GameplayBehaviorKind::Lua,
                                        Utf8Path(destination),
                                        "NewBehavior",
                                        project,
                                        [&](std::string_view,
                                            const std::filesystem::path &initialDirectory) -> std::optional<std::filesystem::path> {
        ++browsed;
        CHECK(initialDirectory == (destinationExists ? destination : project));
        CHECK(std::filesystem::is_directory(initialDirectory));
        return std::nullopt;
    },
                                        {}};
    const auto draw = [&] {
        gui.imgui.BeginFrame();
        static_cast<void>(modal.Draw());
        gui.imgui.EndFrame();
    };
    draw();
    draw();
    draw();
    const auto *field = FindModalChild("##GameplayBehaviorDestination");
    REQUIRE(field != nullptr);
    auto &io = ImGui::GetIO();
    io.AddMousePosEvent(field->Pos.x + field->Size.x + Ui::ScaledLayoutValue(15), field->Pos.y + field->Size.y * 0.5F);
    io.AddMouseButtonEvent(0, true);
    draw();
    io.AddMouseButtonEvent(0, false);
    draw();
    CHECK(browsed == 1);
    CHECK(modal.State().Destination() == Utf8Path(destination));
    CHECK(modal.ClosePolicy().allowCloseButton);
    CHECK(modal.ClosePolicy().allowEscape);
}

TEST_CASE("Behavior folder picker retains selected Unicode native destinations", "[unit][editor][gui][behavior][unicode]") {
    using namespace Horo::Editor;
    Horo::Tests::OwnedTestDirectory owned{"behavior-select"};
    const auto project = owned.Path() / std::filesystem::path{u8"\u00e7al\u0131\u015fma \u56fe"};
    const auto scripts = Horo::ProjectLayout::ScriptsRoot(project);
    const auto chosen = scripts / std::filesystem::path{u8"\u56fe behaviors"};
    std::filesystem::create_directories(chosen);
    Tests::EditorGuiContextFixture gui;
    UseBehaviorLocale(gui, "en-US");
    unsigned browsed{};
    GameplayBehaviorFilenameModal modal{gui.context,
                                        GameplayBehaviorKind::Lua,
                                        Utf8Path(scripts),
                                        "NewBehavior",
                                        project,
                                        [&](std::string_view, const std::filesystem::path &initial) {
        ++browsed;
        CHECK(initial == scripts);
        return std::optional{chosen};
    },
                                        {}};
    const auto draw = [&] {
        gui.imgui.BeginFrame();
        static_cast<void>(modal.Draw());
        gui.imgui.EndFrame();
    };
    draw();
    draw();
    draw();
    const auto *field = FindModalChild("##GameplayBehaviorDestination");
    REQUIRE(field != nullptr);
    auto &io = ImGui::GetIO();
    io.AddMousePosEvent(field->Pos.x + field->Size.x + Ui::ScaledLayoutValue(15), field->Pos.y + field->Size.y * 0.5F);
    io.AddMouseButtonEvent(0, true);
    draw();
    io.AddMouseButtonEvent(0, false);
    draw();
    draw();
    CHECK(browsed == 1);
    CHECK(modal.State().Destination() == Utf8Path(std::filesystem::weakly_canonical(chosen)));
    CHECK(modal.State().Validation().HasValue());
}

TEST_CASE("Gameplay behavior form keeps validation below an equal-height filename row without scrolling", "[unit][editor][gui][behavior]") {
    using namespace Horo::Editor;
    const auto locale = GENERATE("en-US", "tr-TR");
    const auto kind = GENERATE(GameplayBehaviorKind::Lua, GameplayBehaviorKind::Native);
    const bool validName = GENERATE(true, false);
    const float viewportWidth = GENERATE(688.0F, 520.0F);
    Tests::EditorGuiContextFixture gui{{viewportWidth, 660.0F}};
    UseBehaviorLocale(gui, locale);
    const auto project = std::filesystem::temp_directory_path() / "horo-behavior-presentation";
    GameplayBehaviorFilenameModal
        modal{gui.context, kind, (project / "Assets/Scripts").string(), validName ? "NewBehavior" : "bad/name", project, {}, {}};
    EditorModalHost host{gui.editorEvents, gui.input};
    EditorModalContext context{gui.editorEvents, host};
    REQUIRE(modal.OnOpen(context).HasValue());
    for (unsigned frame = 0; frame < 3; ++frame) {
        gui.imgui.BeginFrame();
        static_cast<void>(modal.Draw());
        gui.imgui.EndFrame();
    }
    const auto *body = FindModalChild("##GameplayBehaviorBody");
    const auto *suffix = FindModalChild("##GameplayBehaviorExtension");
    const auto *destination = FindModalChild("##GameplayBehaviorDestination");
    REQUIRE(body != nullptr);
    REQUIRE(suffix != nullptr);
    REQUIRE(destination != nullptr);
    const auto &metrics = DesignSystem::MetricsFor(Theme::GetActiveTokens(), Ui::ComponentSize::Medium);
    CHECK(suffix->Size.y == Catch::Approx(metrics.minimumHeight));
    CHECK(destination->Size.y == Catch::Approx(metrics.minimumHeight));
    CHECK(suffix->ContentSize.y <= suffix->WorkRect.GetHeight());
    CHECK(suffix->ScrollMax.x == Catch::Approx(0.0F));
    CHECK(suffix->ScrollMax.y == Catch::Approx(0.0F));
    for (const auto *field : {suffix, destination})
        CHECK(field->DC.CursorStartPos.y + field->ContentSize.y * 0.5F == Catch::Approx(field->Pos.y + field->Size.y * 0.5F).margin(1.0F));
    const auto *header = FindModalChild("##ModalHeader");
    const auto *footer = FindModalChild("##ModalFooter");
    REQUIRE(header != nullptr);
    REQUIRE(footer != nullptr);
    CHECK(header->Size.y == Catch::Approx(38.0F));
    CHECK(footer->Size.y == Catch::Approx(60.0F));
    CHECK(body->WindowPadding.x == Catch::Approx(20.0F));
    CHECK(body->ScrollMax.y == Catch::Approx(0.0F).margin(0.5F));
    CHECK(body->Scroll.y == Catch::Approx(0.0F));
    CHECK(destination->Pos.y > suffix->Pos.y + suffix->Size.y + ImGui::GetTextLineHeight());
    CHECK(destination->Pos.y + destination->Size.y <= body->InnerClipRect.Max.y);
}
