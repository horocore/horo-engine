#include "Horo/Editor/EditorUiDockLayout.h"

#include "Horo/Editor/EditorTheme.h"

#include <algorithm>
#include <cfloat>

namespace Horo::Editor::Ui {
    namespace {
        /** @brief Draws the bottom dock chrome and resolves the remaining height for its content. */
        ContentRegionProps PlaceGlobalDock(std::span<const char *const> tabs, int &activeTab, const ImVec2 size,
                                           const Theme::Fonts &fonts) {
            constexpr float tabHeight = 36.0F;
            const ImVec2 position = ImGui::GetCursorScreenPos();
            ImDrawList *drawList = ImGui::GetWindowDrawList();
            drawList->AddRectFilled(position, {position.x + size.x, position.y + tabHeight},
                                    Theme::U32(Theme::Mix(Theme::Bg0(), Theme::Bg1(), 0.18F)));
            drawList->AddLine({position.x, position.y + tabHeight - 1.0F}, {position.x + size.x, position.y + tabHeight - 1.0F},
                              Theme::U32(Theme::BorderStrong()));
            ImGui::SetCursorScreenPos({position.x + 14.0F, position.y});
            activeTab = DrawDockTabs(tabs, activeTab, fonts, tabHeight, DockTabStyle::GlobalDock);
            ImGui::SetCursorScreenPos({position.x, position.y + tabHeight});
            return {.id = "##Content", .size = {size.x, std::max(1.0F, size.y - tabHeight)}};
        }
    }  // namespace

    /** @copydoc DrawDockTabs */
    int DrawDockTabs(const std::span<const char *const> tabs, int activeTab, const Theme::Fonts &fonts, const float height,
                     const DockTabStyle style) {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;

        const float tabH = std::max(1.0F, height);

        // Background (--bg-darkest)
        dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + tabH), Theme::U32(Theme::Bg0()));
        // Bottom border (--border)
        const bool globalDockStyle = style == DockTabStyle::GlobalDock;
        dl->AddLine(ImVec2(pos.x, pos.y + tabH - 1.0f), ImVec2(pos.x + w, pos.y + tabH - 1.0f),
                    Theme::U32(globalDockStyle ? Theme::BorderStrong() : Theme::Border()), 1.0f);

        int clickedTab = -1;

        ImGui::SetCursorScreenPos(pos);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));

        ImFont *font = fonts.sans != nullptr ? fonts.sans : ImGui::GetFont();
        for (std::size_t i = 0; i < tabs.size(); ++i) {
            const bool isActive = (static_cast<int>(i) == activeTab);

            const float tabFontSize = Theme::TextPx::Label();
            const ImVec2 textSize = font->CalcTextSizeA(tabFontSize, FLT_MAX, 0.0F, tabs[i]);
            auto buttonSize = ImVec2(textSize.x + 26.0f, tabH);  // padding 13px * 2

            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::InvisibleButton("##dock_tab", buttonSize))
                clickedTab = static_cast<int>(i);
            ImGui::PopID();

            const bool hovered = ImGui::IsItemHovered();
            ImVec4 textColor = globalDockStyle ? Theme::Dim() : Theme::Muted();
            if (isActive)
                textColor = Theme::Text();
            else if (hovered)
                textColor = globalDockStyle ? Theme::Muted() : Theme::Dim();

            // Draw text
            const float textY = p.y + (tabH - tabFontSize) * 0.5F;
            dl->AddText(font, tabFontSize, ImVec2(p.x + 13.0f, textY), ImGui::GetColorU32(textColor), tabs[i]);

            // Active underline
            if (isActive) {
                dl->AddLine(ImVec2(p.x, p.y + tabH - 1.5f), ImVec2(p.x + buttonSize.x, p.y + tabH - 1.5f), Theme::U32(Theme::Accent()),
                            2.0f);
            }

            ImGui::SameLine();
        }

        ImGui::PopStyleVar();
        ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + tabH));

        return clickedTab != -1 ? clickedTab : activeTab;
    }

    /** @copydoc ScopedGlobalDockRegion::ScopedGlobalDockRegion */
    ScopedGlobalDockRegion::ScopedGlobalDockRegion(std::span<const char *const> tabs, int activeTab, ImVec2 size, const Theme::Fonts &fonts)
        : activeTab_(activeTab), content_(PlaceGlobalDock(tabs, activeTab_, size, fonts)) {}

    /** @copydoc ScopedGlobalDockRegion::ContentOrigin */
    ImVec2 ScopedGlobalDockRegion::ContentOrigin() const noexcept {
        return ImGui::GetCursorScreenPos();
    }

    /** @copydoc ScopedGlobalDockRegion::ContentWidth */
    float ScopedGlobalDockRegion::ContentWidth() const noexcept {
        return std::max(1.0F, ImGui::GetContentRegionAvail().x);
    }
}  // namespace Horo::Editor::Ui
