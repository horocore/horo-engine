#pragma once

#include "../mcp/McpAuthorizationTestSupport.h"
#include "EditorMcpCommandPanel.h"
#include "EditorMcpWorkspaceHost.h"
#include "Horo/Editor/Localization/LocalizationService.h"
#include "Horo/Runtime/Input.h"
#include "helpers/editor_ui/HeadlessImGuiFixture.h"

#include <filesystem>
#include <imgui_internal.h>
#include <utility>

namespace Horo::Editor::Tests {
    struct CommandPanelFixture {
        static constexpr std::string_view Project{"command-panel-project"};
        HeadlessEditorGuiFixture gui;
        LocalizationService localization{LocaleTag{"en-US"}};
        Input::InputRouter input;
        bool pumpWorkspace{true};
        EditorMcpWorkspaceHost host{std::make_shared<Mcp::Test::Entropy>()};
        std::shared_ptr<EditorMcpCommandPanel> panel{MakeEditorMcpCommandPanel(host)};

        CommandPanelFixture(const std::string &locale, EditorWorkspaceCommandAccess access) {
            ImGui::GetIO().IniFilename = nullptr;
            ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
            const auto catalog = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" / (locale + ".json");
            REQUIRE(localization.LoadCatalogFile(catalog));
            REQUIRE(localization.Prepare(LocaleTag{locale}));
            REQUIRE(localization.ActivatePrepared());
            REQUIRE(host.Attach(std::move(access)).HasValue());
            panel->Attach(Project, &input);
        }

        ~CommandPanelFixture() {
            panel->OnDetach();
        }

        void Tick() {
            if (pumpWorkspace)
                REQUIRE(host.PumpWorkspaceCommands().HasValue());
            panel->Pump();
        }

        std::string Draw(const bool capture = false) {
            Tick();
            gui.BeginFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({420, 700});
            ImGui::Begin("Command panel fixture", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
            if (capture)
                ImGui::LogToBuffer();
            panel->Draw(ImGui::GetContentRegionAvail(), localization, gui.Fonts());
            std::string drawn;
            if (capture) {
                drawn = ImGui::GetCurrentContext()->LogBuffer.c_str();
                ImGui::LogFinish();
            }
            ImGui::End();
            gui.EndFrame();
            return drawn;
        }

        void Activate(const char *label, const bool text = false) {
            ImGuiWindow *child{};
            for (auto *window : ImGui::GetCurrentContext()->Windows)
                if (window->Active && window->ParentWindow &&
                    std::string_view{window->Name}.find("##McpCommands") != std::string_view::npos)
                    child = window;
            REQUIRE(child);
            ImGui::FocusWindow(child);
            ImGui::ActivateItemByID(child->GetID(label));
            if (text)
                ImGui::GetCurrentContext()->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
            Draw();
        }
    };
}  // namespace Horo::Editor::Tests
