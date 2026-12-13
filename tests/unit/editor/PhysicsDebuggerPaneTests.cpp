#include "editor/physics/debug/PhysicsDebugPresentation.h"
#include "editor/screens/workspace/panels/global_dock/panes/physics/GlobalDockPhysicsPane.h"
#include "helpers/editor_ui/HeadlessEditorGuiFixture.h"

#include <catch2/catch_test_macros.hpp>
#include <imgui_internal.h>
#include <string>

namespace Horo::Editor {
    namespace {
        /** @brief Headless dock with an explicit publication owned outside the pane. */
        struct PhysicsPaneFixture final {
            Tests::EditorGuiContextFixture gui;
            GlobalDockPhysicsPane pane;
            std::shared_ptr<PhysicsDebugPresentation> data = std::make_shared<PhysicsDebugPresentation>();
            std::shared_ptr<EditorPhysicsDebugFrame> frame = std::make_shared<EditorPhysicsDebugFrame>();
            unsigned reads{};

            PhysicsPaneFixture() {
                ImGui::GetIO().IniFilename = nullptr;
                data->stamp = {17, 5, 21};
                auto &bodies = data->sections.front();
                bodies.available = true;
                bodies.rows = {{0, "120.77", "—", "body", {}}, {1, "321.88", "—", "body", {}}};
                frame->current = data->stamp;
                frame->observation = data;
                pane.Attach([this] {
                    ++reads;
                    return frame;
                });
            }

            /** @brief Collect the same text submitted to the shared ImGui controls. */
            std::string Draw(float width = 900.F) {
                gui.imgui.BeginFrame();
                ImGui::SetNextWindowPos({0, 0});
                ImGui::SetNextWindowSize({width + 24, 600});
                ImGui::Begin("Physics preview", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
                ImGui::LogToBuffer();
                pane.Draw(ImGui::GetCursorScreenPos(), width, gui.context);
                const std::string result = ImGui::GetCurrentContext()->LogBuffer.c_str();
                ImGui::LogFinish();
                ImGui::End();
                gui.imgui.EndFrame();
                REQUIRE(ImGui::GetDrawData()->TotalVtxCount > 0);
                return result;
            }
        };
    }  // namespace

    TEST_CASE("Physics dock opens Character evidence from the keyboard and retires it on Play stop", "[editor][gui][character][debugger]") {
        PhysicsPaneFixture fixture;
        constexpr int ordinal = static_cast<int>(PhysicsPaneCategory::Character);
        auto &section = fixture.data->sections[ordinal];
        section.available = true;
        section.rows = {{0, "619 / 82", "7.54", "character.grounded", {}, CharacterPaneDetails{}}};
        fixture.Draw();
        fixture.Draw();
        ImGuiWindow *panel{};
        for (auto *window : ImGui::GetCurrentContext()->Windows)
            if (window->Active && window->ParentWindow && std::string_view{window->ParentWindow->Name} == "Physics preview" &&
                std::string_view{window->Name}.find("##PhysicsDebugger") != std::string_view::npos)
                panel = window;
        REQUIRE(panel);
        ImGui::FocusWindow(panel);
        ImGui::ActivateItemByID(ImHashStr("Combo###PhysicsCategory", 0, panel->GetID("PhysicsCategory")));
        fixture.Draw();
        fixture.Draw();
        const auto &popups = ImGui::GetCurrentContext()->OpenPopupStack;
        REQUIRE(popups.Size == 1);
        auto *popup = popups.back().Window;
        REQUIRE(popup);
        ImGui::FocusWindow(popup);
        const auto option = std::string{"###combo_option_"} + std::to_string(ordinal);
        ImGui::ActivateItemByID(ImHashStr(option.c_str(), 0, popup->GetID(ordinal)));
        fixture.Draw();
        const auto output = fixture.Draw();
        CHECK(output.find("619 / 82") != std::string::npos);
        CHECK(output.find("7.54") != std::string::npos);
        CHECK(output.find("120.77") == std::string::npos);
        fixture.frame.reset();
        CHECK(fixture.Draw().find("619 / 82") == std::string::npos);
    }

    TEST_CASE("Physics dock withdraws stale rows without polling a detached host", "[editor][gui][physics][debugger]") {
        PhysicsPaneFixture fixture;
        for (const float width : {900.F, 240.F}) {
            const auto text = fixture.Draw(width);
            CHECK(text.find("120.77") != std::string::npos);
            CHECK(text.find("321.88") != std::string::npos);
            CHECK(text.find("PF Enemy") == std::string::npos);
            ++fixture.frame->current.revision;
            CHECK(fixture.Draw(width).find("120.77") == std::string::npos);
            fixture.frame->current = fixture.data->stamp;
        }
        fixture.frame.reset();
        CHECK(fixture.Draw().find("120.77") == std::string::npos);
        const auto calls = fixture.reads;
        fixture.pane.Attach({});
        CHECK(fixture.Draw().find("321.88") == std::string::npos);
        CHECK(fixture.reads == calls);
    }

    TEST_CASE("Physics dock search filters the displayed identity including the generation", "[editor][gui][physics][debugger]") {
        PhysicsPaneFixture fixture;
        fixture.Draw();
        auto &io = ImGui::GetIO();
        io.AddMousePosEvent(82.F, 30.F);
        io.AddMouseButtonEvent(0, true);
        fixture.Draw();
        io.AddMouseButtonEvent(0, false);
        fixture.Draw();
        io.AddInputCharactersUTF8(".88");
        const auto result = fixture.Draw();
        CHECK(result.find("120.77") == std::string::npos);
        CHECK(result.find("321.88") != std::string::npos);
    }
}  // namespace Horo::Editor
