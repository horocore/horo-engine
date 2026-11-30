#pragma once

#include "Horo/Editor/EditorTheme.h"

#include <imgui.h>

namespace Horo::Editor::Tests {
    /** @brief Owns a minimal Dear ImGui context and its shared test font roles. */
    struct ImGuiTestContext {
        explicit ImGuiTestContext(const ImVec2 displaySize) {
            IMGUI_CHECKVERSION();
            previous = ImGui::GetCurrentContext();
            context = ImGui::CreateContext();
            ImGui::SetCurrentContext(context);
            io = &ImGui::GetIO();
            io->DisplaySize = displaySize;
            io->DeltaTime = 1.0F / 60.0F;
            io->Fonts->AddFontDefault();
            static_cast<void>(io->Fonts->Build());
            ImFont *defaultFont = io->Fonts->Fonts.front();
            fonts = {.sans = defaultFont, .sansCompact = defaultFont, .sansEmphasis = defaultFont, .icon = defaultFont};
        }

        ~ImGuiTestContext() {
            ImGui::DestroyContext(context);
            ImGui::SetCurrentContext(previous);
        }

        ImGuiTestContext(const ImGuiTestContext &) = delete;
        ImGuiTestContext &operator=(const ImGuiTestContext &) = delete;

        ImGuiContext *context{}, *previous{};
        ImGuiIO *io{nullptr};
        Horo::Editor::Theme::Fonts fonts;
    };

    /** @brief Renders one complete Dear ImGui test frame. */
    template <typename DrawFrame> void RenderImGuiFrame(DrawFrame &&drawFrame) {
        ImGui::NewFrame();
        drawFrame();
        ImGui::Render();
    }
}  // namespace Horo::Editor::Tests
