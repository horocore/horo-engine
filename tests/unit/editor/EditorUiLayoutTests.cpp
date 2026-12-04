#include "Horo/Editor/EditorUiDockLayout.h"
#include "Horo/Editor/EditorUiLayout.h"
#include "Horo/Editor/EditorUiModalStack.h"
#include "helpers/editor_ui/ComponentImGuiFixture.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <imgui_internal.h>
#include <algorithm>
#include <array>
#include <cfloat>
#include <string_view>

namespace {
    using Horo::Editor::Tests::ImGuiTestContext;
    using Horo::Editor::Tests::RenderImGuiFrame;

    /** @brief Verifies that moving a modal leaves no stale content extents in its root or child windows. */
    void CheckModalScrollBounds(const std::string_view prefix) {
        for (const auto *window : ImGui::GetCurrentContext()->Windows) {
            if (!window->Active || !std::string_view{window->Name}.starts_with(prefix))
                continue;
            INFO(window->Name);
            CHECK(window->ScrollMax.x == 0.0F);
            CHECK(window->ScrollMax.y == 0.0F);
        }
    }
}  // namespace

TEST_CASE("Content region applies padding and restores its parent", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor::Ui;
    ImGuiTestContext imgui{{640.0F, 480.0F}};
    RenderImGuiFrame([] {
        ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({600, 450}, ImGuiCond_Always);
        ImGui::Begin("Content region test");
        const auto origin = ImGui::GetWindowPos();
        const auto padding = ImGui::GetStyle().WindowPadding;
        const auto background = ImGui::GetStyleColorVec4(ImGuiCol_ChildBg);
        {
            const ScopedContentRegion region({.id = "test-region",
                                              .size = {220.0F, 110.0F},
                                              .padding = {12.0F, 8.0F},
                                              .background = ImVec4{0.25F, 0.5F, 0.75F, 1.0F},
                                              .scroll = ContentRegionScroll::AlwaysVertical});
            REQUIRE(region.IsVisible());
            const auto child = ImGui::GetWindowPos();
            const auto content = ImGui::GetCursorScreenPos();
            CHECK(content.x - child.x == Catch::Approx(12.0F));
            CHECK(content.y - child.y == Catch::Approx(8.0F));
            CHECK(ImGui::GetStyleColorVec4(ImGuiCol_ChildBg).z == Catch::Approx(0.75F));
        }
        CHECK(ImGui::GetWindowPos().x == origin.x);
        CHECK(ImGui::GetWindowPos().y == origin.y);
        CHECK(ImGui::GetStyle().WindowPadding.x == padding.x);
        CHECK(ImGui::GetStyle().WindowPadding.y == padding.y);
        CHECK(ImGui::GetStyleColorVec4(ImGuiCol_ChildBg).z == background.z);
        ImGui::End();
    });
}

TEST_CASE("Vertical form stack fits narrow hosts and centers within wide hosts", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor::Ui;

    ImGuiTestContext imgui{{640.0F, 480.0F}};
    char name[16]{};
    char description[16]{};
    for (const float hostWidth : {190.0F, 540.0F}) {
        CAPTURE(hostWidth);
        float availableWidth = 0.0F;
        ImVec2 origin{};
        ImRect first{};
        ImRect second{};
        ImRect compact{};
        const auto drawInput = [](const char *id, auto &buffer) {
            ImGui::InputText(id, buffer, sizeof(buffer));
            return ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        };
        const auto draw = [&] {
            ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
            ImGui::SetNextWindowSize({hostWidth, 380.0F}, ImGuiCond_Always);
            ImGui::Begin("Vertical form stack test");
            availableWidth = ImGui::GetContentRegionAvail().x;
            origin = ImGui::GetCursorScreenPos();
            VerticalStack({.id = "form",
                           .padding = {10.0F, 7.0F},
                           .spacing = 13.0F,
                           .alignment = StackAlignment::Center,
                           .maxWidth = 280.0F},
                          [&] {
                              first = drawInput("##name", name);
                              ImGui::SetNextItemWidth(72.0F);
                              compact = drawInput("##compact", name);
                          },
                          [&] { second = drawInput("##description", description); });
            ImGui::End();
        };
        RenderImGuiFrame(draw);
        RenderImGuiFrame(draw);

        const float width = std::min(availableWidth, ScaledLayoutValue(280.0F));
        const float horizontalPadding = ScaledLayoutValue(10.0F);
        CHECK(first.Min.x - origin.x == Catch::Approx((availableWidth - width) * 0.5F + horizontalPadding).margin(1.0F));
        CHECK(first.Min.y - origin.y == Catch::Approx(ScaledLayoutValue(7.0F)).margin(1.0F));
        CHECK(first.GetWidth() == Catch::Approx(width - 2.0F * horizontalPadding).margin(1.0F));
        CHECK(second.Min.x == first.Min.x);
        CHECK(second.Max.x == first.Max.x);
        CHECK(compact.GetWidth() == Catch::Approx(72.0F));
        CHECK(second.Min.y - compact.Max.y == Catch::Approx(ScaledLayoutValue(13.0F)).margin(1.0F));
    }
}

TEST_CASE("A filling stack uses the height left after earlier controls", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor::Ui;

    ImGuiTestContext imgui{{640.0F, 480.0F}};
    for (const float hostHeight : {360.0F, 190.0F}) {
        CAPTURE(hostHeight);
        float remainingHeight = 0.0F;
        float stackHeight = 0.0F;
        float scrollRange = 0.0F;
        const auto draw = [&] {
            ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
            ImGui::SetNextWindowSize({320.0F, hostHeight}, ImGuiCond_Always);
            ImGui::Begin("Filling stack host");
            ImGui::Button("Above stack");
            remainingHeight = ImGui::GetContentRegionAvail().y;
            VerticalStack({.id = "filling-stack", .padding = {10.0F, 7.0F}, .fillHeight = true}, [&] {
                stackHeight = ImGui::GetWindowHeight();
                scrollRange = ImGui::GetScrollMaxY();
                ImGui::Dummy({8.0F, 220.0F});
            });
            ImGui::End();
        };
        RenderImGuiFrame(draw);
        RenderImGuiFrame(draw);
        CHECK(stackHeight == Catch::Approx(remainingHeight).margin(1.0F));
        CHECK((scrollRange > 0.0F) == (hostHeight == 190.0F));
    }
}

TEST_CASE("Bottom dock lays out its body and distinguishes tabs with identical labels", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::Ui;

    ImGuiTestContext imgui{{640.0F, 480.0F}};
    const std::array tabs{"Pane", "Pane"};
    ImVec2 origin{};
    int selected = 0;
    const auto draw = [&] {
        ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({540.0F, 380.0F}, ImGuiCond_Always);
        ImGui::Begin("Bottom dock layout");
        origin = ImGui::GetCursorScreenPos();
        {
            const ScopedGlobalDockRegion dock(tabs, selected, {300.0F, 160.0F}, imgui.fonts);
            selected = dock.ActiveTab();
            CHECK(dock.ContentOrigin().x == Catch::Approx(origin.x));
            CHECK(dock.ContentOrigin().y - origin.y == Catch::Approx(36.0F));
            CHECK(dock.ContentWidth() == Catch::Approx(300.0F));
            CHECK(ImGui::GetWindowHeight() == Catch::Approx(124.0F));
        }
        ImGui::End();
    };

    RenderImGuiFrame(draw);
    REQUIRE(selected == 0);
    const float tabWidth = imgui.fonts.sans->CalcTextSizeA(Theme::TextPx::Label(), FLT_MAX, 0.0F, tabs[0]).x + 26.0F;
    imgui.io->AddMousePosEvent(origin.x + 14.0F + tabWidth * 1.5F, origin.y + 18.0F);
    imgui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RenderImGuiFrame(draw);
    imgui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RenderImGuiFrame(draw);
    CHECK(selected == 1);
}

TEST_CASE("Modal body stack scrolls above a fixed footer", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor::Ui;

    ImGuiTestContext imgui{{640.0F, 480.0F}};
    const auto draw = [&](const float availableHeight, const bool settled) {
        ScopedModalShell modal({.id = "ModalBodyStackTest",
                                .title = "Choose a destination for the selected objects in this project and confirm the new location",
                                .requestedSize = {220.0F, 440.0F},
                                .viewportPadding = 0.0F,
                                .minimumWidth = 0.0F,
                                .minimumHeight = 0.0F,
                                .headerHeight = 38.0F,
                                .footerHeight = 50.0F,
                                .placementRegion = ModalPlacementRegion{{0.0F, 0.0F}, {220.0F, availableHeight}},
                                .titleFontSize = 16.0F},
                               imgui.fonts);
        const auto bodyTop = ImGui::GetCursorScreenPos().y;
        const auto modalTop = ImGui::GetWindowPos().y;
        bool drewBody = false;
        float bodyBottom = 0.0F;
        float scrollRange = 0.0F;
        ModalBodyStack(modal, {.id = "body", .padding = {10.0F, 8.0F}, .spacing = 12.0F}, [&] {
            drewBody = true;
            bodyBottom = ImGui::GetWindowPos().y + ImGui::GetWindowHeight();
            scrollRange = ImGui::GetScrollMaxY();
            ImGui::Dummy({1.0F, 250.0F});
        });

        if (availableHeight == 60.0F) {
            CHECK_FALSE(drewBody);
            return;
        }

        CAPTURE(availableHeight, settled, modal.BodyHeight(), scrollRange);
        REQUIRE(drewBody);
        CHECK(bodyTop - modalTop > ScaledLayoutValue(38.0F));
        modal.BeginFooter({0.0F, 0.0F});
        CHECK(ImGui::GetWindowPos().y == Catch::Approx(bodyBottom).margin(1.0F));
        CHECK(ImGui::GetScrollMaxY() == 0.0F);
        modal.EndFooter();
        if (settled)
            CHECK((scrollRange > 0.0F) == (availableHeight == 260.0F));
    };

    for (const float height : {440.0F, 260.0F, 60.0F}) {
        // ImGui resolves scrollbar ranges from the preceding frame's contents.
        RenderImGuiFrame([&] { draw(height, false); });
        RenderImGuiFrame([&] { draw(height, true); });
    }
}

TEST_CASE("Shared modal shell close icon requests dismissal", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::Ui;

    ImGuiTestContext imgui{{1280.0F, 720.0F}};
    const auto draw = [&] {
        ImGui::NewFrame();
        bool closeRequested = false;
        {
            ScopedModalShell modal({.id = "ModalCloseTest",
                                    .title = "Import Assets",
                                    .requestedSize = {1000.0F, 690.0F},
                                    .headerHeight = 38.0F,
                                    .footerHeight = 68.0F},
                                   imgui.fonts);
            closeRequested = modal.CloseRequested();
        }
        ImGui::Render();
        return closeRequested;
    };

    REQUIRE_FALSE(draw());
    const ImGuiWindow *window = ImGui::FindWindowByName("ModalCloseTest");
    REQUIRE(window != nullptr);
    imgui.io->AddMousePosEvent(window->Pos.x + window->Size.x - 36.0F, window->Pos.y + 19.0F);
    imgui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    REQUIRE_FALSE(draw());
    imgui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    REQUIRE(draw());
}

TEST_CASE("Shared modal shell supports full-header dragging and remains inside the work area", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::Ui;

    ImGuiTestContext imgui{{1280.0F, 720.0F}};
    const auto drawModal = [&] {
        ScopedModalShell modal(
            {
                .id = "MovableModalShellTest",
                .title = "Movable Modal",
                .requestedSize = {640.0F, 480.0F},
                .headerHeight = 48.0F,
            },
            imgui.fonts);
    };

    RenderImGuiFrame(drawModal);
    const ImGuiWindow *window = ImGui::FindWindowByName("MovableModalShellTest");
    REQUIRE(window != nullptr);
    const ImVec2 initialPosition = window->Pos;

    ImGuiIO &io = *imgui.io;
    // Begin over the visible title text rather than the empty middle of the header.
    io.AddMousePosEvent(initialPosition.x + 28.0F, initialPosition.y + 24.0F);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RenderImGuiFrame(drawModal);
    io.AddMousePosEvent(-400.0F, -300.0F);
    RenderImGuiFrame(drawModal);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RenderImGuiFrame(drawModal);

    window = ImGui::FindWindowByName("MovableModalShellTest");
    REQUIRE(window != nullptr);
    REQUIRE(window->Pos.x == Catch::Approx(ImGui::GetMainViewport()->WorkPos.x));
    REQUIRE(window->Pos.y == Catch::Approx(ImGui::GetMainViewport()->WorkPos.y));
    CheckModalScrollBounds("MovableModalShellTest");

    // The right side of the header remains draggable outside the close action.
    io.AddMousePosEvent(window->Pos.x + window->Size.x - 80.0F, window->Pos.y + 24.0F);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RenderImGuiFrame(drawModal);
    io.AddMousePosEvent(2000.0F, 1400.0F);
    RenderImGuiFrame(drawModal);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RenderImGuiFrame(drawModal);

    window = ImGui::FindWindowByName("MovableModalShellTest");
    REQUIRE(window != nullptr);
    const ImVec2 workMaximum{ImGui::GetMainViewport()->WorkPos.x + ImGui::GetMainViewport()->WorkSize.x - window->Size.x,
                             ImGui::GetMainViewport()->WorkPos.y + ImGui::GetMainViewport()->WorkSize.y - window->Size.y};
    REQUIRE(window->Pos.x == Catch::Approx(workMaximum.x));
    REQUIRE(window->Pos.y == Catch::Approx(workMaximum.y));
    CheckModalScrollBounds("MovableModalShellTest");
}
