#pragma once

/** @file AccessibilityContrastPanel.h @brief Mounts contrast inspection in the Editor workspace. */

#include "AccessibilityContrastView.h"
#include "Horo/Editor/IWorkspacePanel.h"
#include "Horo/Foundation/DataBus.h"

namespace Horo::Editor {
    class IEditorViewportSurface;

    /** @brief Persistent developer tool for composed sRGB drafts and explicit token/native style pair inspection. */
    class AccessibilityContrastPanel final : public IWorkspacePanel {
    public:
        static constexpr auto kTextScope = AccessibilityContrastView::kTextScope;

        /** @brief Creates a tool with an opaque white-on-black draft and standard text thresholds. */
        AccessibilityContrastPanel() : IWorkspacePanel(kTextScope) {}

        /** @copydoc IWorkspacePanel::GetId */
        [[nodiscard]] std::string GetId() const override;
        /** @copydoc IWorkspacePanel::GetDisplayName */
        [[nodiscard]] std::string GetDisplayName() const override;
        /** @copydoc IWorkspacePanel::GetDefaultDockArea */
        [[nodiscard]] WorkspaceDockArea GetDefaultDockArea() const override;
        /** @copydoc IWorkspacePanel::GetObservedEventTypes */
        [[nodiscard]] std::vector<std::string> GetObservedEventTypes() const override;
        /** @copydoc IWorkspacePanel::OnAttach */
        void OnAttach(PanelContext &context) override;
        /** @copydoc IWorkspacePanel::OnDetach */
        void OnDetach() override;
        /** @copydoc IWorkspacePanel::OnPresentationHidden */
        void OnPresentationHidden(EditorWorkspaceViewCommandData &command) override;
        /** @copydoc IWorkspacePanel::DrawIcon */
        void DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, ImU32 color) override;
        /** @copydoc IWorkspacePanel::DrawPanel */
        void DrawPanel(const ImVec2 &position, const ImVec2 &size, const EditorWorkspaceViewModel &viewModel,
                       EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) override;

    private:
        class ViewportColorPreview final : public IAccessibilityColorPreview {
        public:
            IEditorViewportSurface *viewport{};
            [[nodiscard]] Result<void> Request(const std::optional<Accessibility::ColorblindSettings> &settings) override;
        };

        /** @brief Supplies the preview request only while the host-bound renderer is available. */
        [[nodiscard]] IAccessibilityColorPreview *ActiveColorPreview() noexcept;

        AccessibilityContrastView view_;
        ViewportColorPreview colorPreview_;
        Subscription panelClosed_;
    };
}  // namespace Horo::Editor
