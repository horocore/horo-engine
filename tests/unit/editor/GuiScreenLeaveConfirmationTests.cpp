#include "Horo/Editor/EditorUiLayout.h"
#include "editor/screens/LeaveConfirmationView.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <filesystem>
#include <imgui_internal.h>
#include <optional>
#include <string>
#include <string_view>

TEST_CASE("Leave confirmations use padded shared modal chrome and localized responsive actions", "[editor][gui][leave-confirmation]") {
    using namespace Horo::Editor;
    const float width = GENERATE(280.0F, 800.0F);
    const auto locale = GENERATE("en-US", "tr-TR");
    Tests::EditorGuiContextFixture fixture{{width, 720}};
    REQUIRE(fixture.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" /
                                                 (std::string{locale} + ".json")));
    REQUIRE(fixture.localization.Prepare(LocaleTag{locale}));
    REQUIRE(fixture.localization.ActivatePrepared());
    const LeaveRequirement requirement{LeaveRequirementKind::DirtyDocument,
                                       1,
                                       1,
                                       {LeaveAction::Save, LeaveAction::Discard, LeaveAction::Stay}};
    for (int frame = 0; frame < 3; ++frame) {
        fixture.imgui.BeginFrame();
        CHECK_FALSE(DrawLeaveConfirmation(requirement, fixture.context).has_value());
        fixture.imgui.EndFrame();
        const auto *modal = ImGui::FindWindowByName("LeaveConfirmation");
        REQUIRE(modal);
        CHECK((modal->Flags & ImGuiWindowFlags_Modal) != 0);
        CHECK((modal->Flags & ImGuiWindowFlags_NoTitleBar) != 0);
        CHECK(modal->ScrollMax.x == 0);
        bool foundBody = false;
        bool foundFooter = false;
        for (const auto *window : ImGui::GetCurrentContext()->Windows) {
            if (window->ParentWindow != modal)
                continue;
            const std::string_view name{window->Name};
            if (name.find("##LeaveBody") != std::string_view::npos) {
                foundBody = true;
                CHECK(window->WindowPadding.x == Catch::Approx(Ui::ScaledLayoutValue(20)));
                CHECK(window->WindowPadding.y == Catch::Approx(Ui::ScaledLayoutValue(16)));
                CHECK(window->ScrollMax.x == 0);
            }
            if (name.find("##ModalFooter") != std::string_view::npos) {
                foundFooter = true;
                CHECK(window->WindowPadding.x == Catch::Approx(Ui::ScaledLayoutValue(20)));
                CHECK(window->DC.CursorMaxPos.x <= window->WorkRect.Max.x + 1);
                CHECK(window->ScrollMax.x == 0);
            }
        }
        CHECK(foundBody);
        CHECK(foundFooter);
    }
}

TEST_CASE("Leave confirmation close actions map only to an allowed Stay action", "[editor][gui][leave-confirmation]") {
    using namespace Horo::Editor;
    const bool allowStay = GENERATE(true, false);
    const bool useEscape = GENERATE(true, false);
    Tests::EditorGuiContextFixture fixture;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    REQUIRE(fixture.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json"));
    REQUIRE(fixture.localization.Prepare(LocaleTag{"en-US"}));
    REQUIRE(fixture.localization.ActivatePrepared());
    LeaveRequirement requirement{LeaveRequirementKind::DirtyDocument, 1, 1, {LeaveAction::Save, LeaveAction::Discard}};
    if (allowStay)
        requirement.allowedActions.push_back(LeaveAction::Stay);
    std::optional<LeaveAction> selected;
    for (int frame = 0; frame < 3; ++frame) {
        if (frame == 2 && useEscape)
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
        fixture.imgui.BeginFrame();
        if (frame == 2 && !useEscape) {
            auto &gui = *ImGui::GetCurrentContext();
            const auto *modal = ImGui::FindWindowByName("LeaveConfirmation");
            REQUIRE(modal);
            for (auto *window : gui.Windows) {
                if (window->ParentWindow != modal || std::string_view{window->Name}.find("##ModalHeader") == std::string_view::npos)
                    continue;
                const auto id = ImHashStr("##close", 0, ImHashStr("##ModalClose", 0, window->ID));
                ImGui::FocusWindow(window);
                ImGui::SetFocusID(id, window);
                gui.NavLayer = ImGuiNavLayer_Main;
                gui.NavActivateId = gui.NavActivateDownId = gui.NavActivatePressedId = id;
            }
        }
        selected = DrawLeaveConfirmation(requirement, fixture.context);
        fixture.imgui.EndFrame();
    }
    if (allowStay) {
        REQUIRE(selected.has_value());
        CHECK(*selected == LeaveAction::Stay);
        CHECK(ImGui::GetCurrentContext()->OpenPopupStack.empty());
    } else
        CHECK_FALSE(selected.has_value());
}
