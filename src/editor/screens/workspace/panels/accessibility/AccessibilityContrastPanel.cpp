#include "AccessibilityContrastPanel.h"

#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorWorkspaceEvents.h"
#include "Horo/Editor/WorkspacePanelContext.h"
#include "editor/renderer/EditorViewportSurface.h"

namespace Horo::Editor {
    /** @copydoc AccessibilityContrastPanel::GetId */
    std::string AccessibilityContrastPanel::GetId() const {
        return "horo.accessibility_contrast";
    }

    /** @copydoc AccessibilityContrastPanel::GetDisplayName */
    std::string AccessibilityContrastPanel::GetDisplayName() const {
        return "workspace.accessibility_contrast.title";
    }

    /** @copydoc AccessibilityContrastPanel::GetDefaultDockArea */
    WorkspaceDockArea AccessibilityContrastPanel::GetDefaultDockArea() const {
        return WorkspaceDockArea::Right;
    }

    /** @copydoc AccessibilityContrastPanel::GetObservedEventTypes */
    std::vector<std::string> AccessibilityContrastPanel::GetObservedEventTypes() const {
        return {WorkspacePanelClosedEvent::HoroEventTypeName};
    }

    /** @copydoc AccessibilityContrastPanel::OnAttach */
    void AccessibilityContrastPanel::OnAttach(PanelContext &context) {
        colorPreview_.viewport = context.viewportRenderer;
        panelClosed_ = context.dataBus.Subscribe<WorkspacePanelClosedEvent>([this](const WorkspacePanelClosedEvent &event) {
            if (event.panelId == GetId())
                view_.Withdraw(ActiveColorPreview());
        });
    }

    /** @copydoc AccessibilityContrastPanel::OnDetach */
    void AccessibilityContrastPanel::OnDetach() {
        panelClosed_.Reset();
        view_.Withdraw(ActiveColorPreview());
        colorPreview_.viewport = nullptr;
    }

    /** @copydoc AccessibilityContrastPanel::OnPresentationHidden */
    void AccessibilityContrastPanel::OnPresentationHidden(EditorWorkspaceViewCommandData &) {
        view_.Withdraw(ActiveColorPreview());
    }

    /** @copydoc AccessibilityContrastPanel::DrawIcon */
    void AccessibilityContrastPanel::DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, const ImU32 color) {
        AccessibilityContrastView::DrawIcon(drawList, position, size, color);
    }

    /** @copydoc AccessibilityContrastPanel::DrawPanel */
    void AccessibilityContrastPanel::DrawPanel(const ImVec2 &, const ImVec2 &size, const EditorWorkspaceViewModel &,
                                               EditorWorkspaceViewCommandData &, const EditorGuiContext &context) {
        view_.Draw(size, {context.localization, context.theme.fonts, ActiveColorPreview()});
    }

    /** @copydoc AccessibilityContrastPanel::ActiveColorPreview */
    IAccessibilityColorPreview *AccessibilityContrastPanel::ActiveColorPreview() noexcept {
        return colorPreview_.viewport ? &colorPreview_ : nullptr;
    }

    /** @copydoc IAccessibilityColorPreview::Request */
    Result<void> AccessibilityContrastPanel::ViewportColorPreview::Request(
        const std::optional<Accessibility::ColorblindSettings> &settings) {
        return viewport->RequestColorAccessibilityPreview(settings);
    }
}  // namespace Horo::Editor
