#pragma once

#include "Horo/Editor/EditorTheme.h"

#include <imgui.h>

namespace Horo::Editor::Tests {
    class HeadlessEditorGuiFixture {
    public:
        explicit HeadlessEditorGuiFixture(const ImVec2 displaySize = {1280.0F, 800.0F}) {
            IMGUI_CHECKVERSION();
            ImGui::CreateContext();
            ImGuiIO &io = ImGui::GetIO();
            io.DisplaySize = displaySize;
            io.DeltaTime = 1.0F / 60.0F;
            ImFont *const defaultFont = (io.FontDefault = io.Fonts->AddFontDefault());
            static_cast<void>(io.Fonts->Build());
            fonts_ = {.sans = defaultFont, .sansCompact = defaultFont, .sansEmphasis = defaultFont, .icon = defaultFont};
        }

        ~HeadlessEditorGuiFixture() {
            ImGui::DestroyContext();
        }

        HeadlessEditorGuiFixture(const HeadlessEditorGuiFixture &) = delete;
        HeadlessEditorGuiFixture &operator=(const HeadlessEditorGuiFixture &) = delete;

        [[nodiscard]] const Theme::Fonts &Fonts() const noexcept {
            return fonts_;
        }

        void BeginFrame() const {
            ImGui::NewFrame();
        }

        void EndFrame() const {
            ImGui::Render();
        }

    private:
        Theme::Fonts fonts_{};
    };
}  // namespace Horo::Editor::Tests
