#pragma once

#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Foundation/DataBus.h"
#include "editor/screens/workspace/panels/viewport/sources/WorldSourceViewportTool.h"

#include <catch2/catch_test_macros.hpp>
#include <imgui.h>
#include <imgui_internal.h>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace Horo::Editor::Tests::WorldSourceViewport {
    class Labels final : public ILocalizationService {
    public:
        const std::string &Get(std::string_view, std::string_view key) const override {
            if (key == "workspace.world_sources.unavailable") {
                static const std::string unavailable{"Open a partitioned world to edit streaming sources."};
                return unavailable;
            }
            const auto [entry, inserted] = labels_.try_emplace(std::string{key}, key == "workspace.world_sources.title" ||
                                                                                         key == "workspace.content_browser.location.sources"
                                                                                     ? "Sources"
                                                                                     : std::string{key});
            static_cast<void>(inserted);
            return entry->second;
        }

    private:
        mutable std::unordered_map<std::string, std::string> labels_;
    };

    struct GuiOwner {
        GuiOwner() {
            IMGUI_CHECKVERSION();
            ImGui::CreateContext();
            auto &io = ImGui::GetIO();
            io.IniFilename = nullptr;
            io.LogFilename = nullptr;
            io.DisplaySize = {1280, 720};
            io.DeltaTime = 1.0F / 60.0F;
            io.Fonts->AddFontDefault();
            static_cast<void>(io.Fonts->Build());
        }

        ~GuiOwner() {
            ImGui::DestroyContext();
        }
    };

    struct FrameOptions {
        bool eligible{true};
        bool focused{true};
        ImVec2 size{640, 480};
        ImVec2 origin{};
        Math::ClipDepthRange depth{Math::ClipDepthRange::NegativeOneToOne};
        std::optional<std::string_view> activate;
        bool popupAction{};
    };

    /** @brief Headless ImGui frames exercise the actual viewport adapter without a GPU or substitute command producer. */
    struct Harness {
        GuiOwner gui;
        EngineDataBus engine;
        EditorDataBus editor;
        Labels localization;
        Theme::Fonts fonts{.sans = ImGui::GetIO().Fonts->Fonts.front(),
                           .sansCompact = ImGui::GetIO().Fonts->Fonts.front(),
                           .sansEmphasis = ImGui::GetIO().Fonts->Fonts.front()};
        ThemeContext theme{.fonts = fonts};
        EditorSettingsSnapshot settings{};
        EditorGuiContext context{.engineEvents = engine,
                                 .editorEvents = editor,
                                 .localization = localization,
                                 .theme = theme,
                                 .settings = settings};

        struct StepResult {
            bool captured{};
            std::optional<WorldSourceToolCommand> intent;
        };

        void Begin(ImVec2 size) {
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
            ImGui::SetNextWindowSize(size, ImGuiCond_Always);
            if (ImGui::GetCurrentContext()->OpenPopupStack.empty())
                ImGui::SetNextWindowFocus();
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
            ImGui::Begin("WorldSourceInput", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize |
                             ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar);
        }

        void End() {
            ImGui::End();
            ImGui::PopStyleVar();
            ImGui::Render();
        }

        /** @brief Delivers keyboard activation to an actual submitted widget, never manufacturing an editor command. */
        void Activate(std::string_view label, ImGuiWindow &window) {
            auto &state = *ImGui::GetCurrentContext();
            ImGui::FocusWindow(&window);
            const auto id = window.GetID(label.data(), label.data() + label.size());
            state.NavActivateId = id;
            state.NavActivateDownId = id;
            state.NavActivatePressedId = id;
            state.NavActivateFlags = ImGuiActivateFlags_PreferTweak;
            state.NavInputSource = ImGuiInputSource_Keyboard;
        }

        StepResult Step(WorldSourceViewportTool &tool, const WorldSourceViewportTool::View &view, ImVec2 mouse, bool down,
                        const FrameOptions &options = {}) {
            auto &io = ImGui::GetIO();
            io.MousePos = mouse;
            io.MouseDown[0] = down;
            Begin(options.size);
            if (!options.focused)
                ImGui::SetWindowFocus(nullptr);
            if (options.activate) {
                auto *window = ImGui::GetCurrentWindow();
                if (options.popupAction) {
                    REQUIRE_FALSE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
                    window = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
                    REQUIRE(window != nullptr);
                }
                Activate(*options.activate, *window);
            }
            StepResult result;
            result.captured =
                tool.Draw({.draw = *ImGui::GetWindowDrawList(),
                           .origin = options.origin,
                           .size = options.size,
                           .view = view,
                           .toolbar = {{options.origin.x + options.size.x - 160, options.origin.y + options.size.y - 32}, 140, 24},
                           .depth = options.depth,
                           .eligible = options.eligible},
                          result.intent, context);
            End();
            return result;
        }
    };

    /** @brief Opens the actual toolbar popup and warms its layout for keyboard navigation. */
    inline void OpenSources(Harness &harness, WorldSourceViewportTool &tool, const WorldSourceViewportTool::View &view) {
        ImGui::GetIO().DisplaySize = {1920, 2160};
        static_cast<void>(harness.Step(tool, view, {-100, -100}, false));
        REQUIRE(harness.Step(tool, view, {-100, -100}, false, {.activate = "Sources"}).captured);
        REQUIRE(harness.Step(tool, view, {-100, -100}, false).captured);
        REQUIRE_FALSE(ImGui::GetCurrentContext()->OpenPopupStack.empty());
    }

    /** @brief Activates a real localized popup widget through ImGui's keyboard path. */
    inline Harness::StepResult PopupAction(Harness &harness, WorldSourceViewportTool &tool, const WorldSourceViewportTool::View &view,
                                           std::string_view key) {
        static_cast<void>(harness.Step(tool, view, {-100, -100}, false));
        return harness.Step(tool, view, {-100, -100}, false, {.activate = key, .popupAction = true});
    }
}  // namespace Horo::Editor::Tests::WorldSourceViewport
