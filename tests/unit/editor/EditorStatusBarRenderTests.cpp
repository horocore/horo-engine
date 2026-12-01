#include "Horo/Editor/Localization/LocalizationService.h"
#include "editor/status_bar/EditorStatusBar.h"
#include "helpers/editor_ui/ComponentImGuiFixture.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

TEST_CASE("Status bar routes a click only while the host admits interaction", "[editor][status-bar]") {
    using namespace Horo::Editor;
    Tests::ImGuiTestContext imgui{{640.0F, 480.0F}};
    LocalizationService localization{LocaleTag{"en-US"}};
    EditorStatusItemRegistry registry;
    REQUIRE(registry.Register({.id = "test.status", .interactive = true, .actionId = "test.open"}, {.label = "Open"}));

    EditorStatusBar bar(imgui.fonts, localization, registry);
    const bool interactive = GENERATE(true, false);
    const ImVec2 position{0.0F, 400.0F};
    std::optional<EditorStatusItemInvokedEvent> invocation;
    const auto draw = [&] {
        invocation = bar.Draw(position, {640.0F, EditorStatusBar::Height}, {}, interactive);
    };

    Tests::RenderImGuiFrame(draw);
    imgui.io->AddMousePosEvent(position.x + 15.0F, position.y + EditorStatusBar::Height * 0.5F);
    Tests::RenderImGuiFrame(draw);
    imgui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    Tests::RenderImGuiFrame(draw);
    CHECK_FALSE(invocation.has_value());
    imgui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    Tests::RenderImGuiFrame(draw);

    REQUIRE(invocation.has_value() == interactive);
    if (invocation) {
        CHECK(invocation->itemId == "test.status");
        CHECK(invocation->actionId == "test.open");
    }
}
