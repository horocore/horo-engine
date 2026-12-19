#include "editor/screens/workspace/panels/global_dock/GlobalDockPanel.h"

#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorUiDockLayout.h"
#include "Horo/Editor/Localization/ILocalizationService.h"

#include <algorithm>
#include <ranges>
#include <utility>

namespace Horo::Editor {
    /** @copydoc GlobalDockPanel::GlobalDockPanel(std::string_view) */
    GlobalDockPanel::GlobalDockPanel(const std::string_view initialPaneId) : IWorkspacePanel(kTextScope), activePaneId_{initialPaneId} {}

    bool GlobalDockPanel::RegisterPane(std::unique_ptr<IGlobalDockPane> pane) {
        if (attached_ || pane == nullptr || pane->Id().empty())
            return false;
        if (FindPane(pane->Id()))
            return false;
        panes_.push_back(std::move(pane));
        return true;
    }

    bool GlobalDockPanel::ActivatePane(const std::string_view paneId) {
        const auto *selected = FindPane(paneId);
        if (!selected)
            return false;
        activePaneId_ = selected->Id();
        return true;
    }

    /** @copydoc GlobalDockPanel::FindPane */
    IGlobalDockPane *GlobalDockPanel::FindPane(const std::string_view paneId) {
        const auto match = std::ranges::find_if(panes_, [paneId](const auto &pane) {
            return pane->Id() == paneId;
        });
        return match == panes_.end() ? nullptr : match->get();
    }

    /** @copydoc GlobalDockPanel::DrawIcon */
    void GlobalDockPanel::DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, const ImU32 color) {
        const float glyphSize = std::min({size.x, size.y, 20.0F});
        const float x = position.x + (size.x - glyphSize) * 0.5F;
        const float y = position.y + (size.y - glyphSize) * 0.5F;
        const float stroke = std::max(1.0F, glyphSize * 0.075F);
        drawList->AddRect({x, y}, {x + glyphSize, y + glyphSize}, color, glyphSize * 0.08F, 0, stroke);
        drawList->AddLine({x + glyphSize * 0.2F, y + glyphSize * 0.34F}, {x + glyphSize * 0.38F, y + glyphSize * 0.5F}, color, stroke);
        drawList->AddLine({x + glyphSize * 0.38F, y + glyphSize * 0.5F}, {x + glyphSize * 0.2F, y + glyphSize * 0.66F}, color, stroke);
        drawList->AddLine({x + glyphSize * 0.5F, y + glyphSize * 0.66F}, {x + glyphSize * 0.78F, y + glyphSize * 0.66F}, color, stroke);
    }

    /** @copydoc GlobalDockPanel::DrawPanel */
    void GlobalDockPanel::DrawPanel(const ImVec2 &position, const ImVec2 &size, const EditorWorkspaceViewModel &viewModel,
                                    EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        static_cast<void>(position);
        std::vector<const char *> tabNames;
        tabNames.reserve(panes_.size());
        for (const auto &pane : panes_)
            tabNames.push_back(context.localization.Get("editor", pane->LabelKey()).c_str());
        const auto active = std::ranges::find_if(panes_, [this](const auto &pane) {
            return pane->Id() == activePaneId_;
        });
        const int activeIndex = active == panes_.end() ? 0 : static_cast<int>(std::distance(panes_.begin(), active));
        const Ui::ScopedGlobalDockRegion content(tabNames, activeIndex, size, context.theme.fonts);
        if (!panes_.empty()) {
            const auto selectedIndex = static_cast<std::size_t>(content.ActiveTab());
            auto &pane = *panes_[selectedIndex];
            activePaneId_ = pane.Id();
            pane.Draw({.contentOrigin = content.ContentOrigin(),
                       .contentWidth = content.ContentWidth(),
                       .viewModel = viewModel,
                       .command = command,
                       .gui = context});
        }
    }

    /** @copydoc GlobalDockPanel::OnAttach */
    void GlobalDockPanel::OnAttach(PanelContext &context) {
        for (auto &pane : panes_)
            pane->Attach(context);
        attached_ = true;
    }

    /** @copydoc GlobalDockPanel::OnDetach */
    void GlobalDockPanel::OnDetach() {
        for (auto &pane : panes_)
            pane->Detach();
        attached_ = false;
    }
}  // namespace Horo::Editor
