#pragma once

#include "Horo/Editor/IWorkspacePanel.h"
#include "Horo/Extensions/EditorViewportHost.h"
#include "ViewportAssetDropInteraction.h"
#include "editor/screens/workspace/panels/viewport/interaction/ViewportInteractionController.h"
#include "navigation/NavigationOverlayLayer.h"
#include "sources/WorldSourceViewportTool.h"

#include <filesystem>
#include <functional>
#include <imgui.h>
#include <memory>
#include <optional>

namespace Horo::Editor {
    class IEditorViewportRenderer;
    class TerrainDocumentHost;
    class TerrainViewportTool;

    class ViewportPanel final : public IWorkspacePanel {
    public:
        /** @brief Catalog scope shared by this surface and its view helpers. */
        static constexpr GuiLocalizationScope kTextScope{"workspace.viewport"};

        /** @brief Creates a surface with its required localization scope. */
        ViewportPanel();
        ~ViewportPanel() override;

        [[nodiscard]] std::string GetId() const override;

        [[nodiscard]] std::string GetDisplayName() const override;
        [[nodiscard]] WorkspaceDockArea GetDefaultDockArea() const override;
        [[nodiscard]] std::vector<std::string> GetObservedEventTypes() const override;

        void OnAttach(PanelContext &ctx) override;
        void OnDetach() override;
        void OnPresentationHidden(EditorWorkspaceViewCommandData &command) override;

        void DrawIcon(ImDrawList *dl, const ImVec2 &pos, const ImVec2 &size, ImU32 color) override;

        void DrawPanel(const ImVec2 &pos, const ImVec2 &size, const EditorWorkspaceViewModel &vm, EditorWorkspaceViewCommandData &cmd,
                       const EditorGuiContext &ctx) override;

    private:
        /** @brief Withdraws an unavailable provider transaction through normal preview rollback. */
        [[nodiscard]] bool CancelUnavailableContribution(Extensions::EditorViewportTool tool, bool eligible,
                                                         EditorWorkspaceViewCommandData &command);
        /** @brief Drains the current capture cancellation and routes any required document rollback. */
        void ConsumePendingInteractionCancellation(EditorWorkspaceViewCommandData &command);
        /** @brief Prepares copied geometry and picks only when the host grants idle viewport input. */
        [[nodiscard]] Extensions::EditorViewportPick PrepareContributions(const ViewportSurfaceLayout &layout,
                                                                          Extensions::EditorViewportTool tool, bool editable, bool canPick);
        /** @brief Draws the prepared provider layer after scene affordances and below toolbar controls. */
        void RenderContributions(ImDrawList &drawList, const ViewportSurfaceLayout &layout) const;

        /** @brief Resolves routed workspace eligibility without overriding a higher-priority input context. */
        [[nodiscard]] bool ViewportInputEligible() const noexcept;
        /** @brief Publishes the desired framebuffer extent to the bound viewport renderer. */
        void RequestViewportExtent(float width, float height) const noexcept;
        /** @brief Publishes Scene renderer presentation settings and any selected authored light. */
        void ConfigureRenderer(const EditorWorkspaceViewModel &viewModel, const EditorGuiContext &context, bool prefabActive) const;
        /** @brief Present an explicitly selected asset-local terrain source without Scene interaction or runtime fallback. */
        bool DrawTerrainSource(ImDrawList &draw, const ViewportSurfaceLayout &layout, const EditorWorkspaceViewModel &model,
                               EditorWorkspaceViewCommandData &command, const EditorGuiContext &context);
        void DrawTerrainTool(ImDrawList &draw, const ViewportSurfaceLayout &layout, const EditorWorkspaceViewModel &model,
                             EditorWorkspaceViewCommandData &command, const EditorGuiContext &context, const TerrainDocumentHost &document);
        void DrawTerrainDocumentError(const ViewportSurfaceLayout &layout, const EditorWorkspaceViewModel &model,
                                      const EditorGuiContext &context) const;
        void DrawInteractiveViewport(ImDrawList &drawList, const ViewportSurfaceLayout &layout, const EditorWorkspaceViewModel &viewModel,
                                     EditorWorkspaceViewCommandData &command, const EditorGuiContext &context,
                                     Math::ClipDepthRange depthRange);

        IEditorViewportRenderer *viewportRenderer_{nullptr};
        Input::InputRouter *inputRouter_{nullptr};
        Input::InputContextToken *workspaceInputContext_{nullptr};
        ViewportInteractionController interaction_;
        WorldSourceViewportTool worldSourceTool_;
        std::unique_ptr<TerrainViewportTool> terrainTool_;
        const NavigationViewportAccess *navigationOverlays_{};
        NavigationOverlayLayer navigationLayer_;
        std::filesystem::path navigationProjectRoot_;
        Extensions::EditorViewportHost *contributions_{};
        Extensions::EditorViewportFrame contributionFrame_;
        Extensions::EditorViewportPick activeContribution_;
        bool lightMarkerFailureReported_{false};
        ViewportAssetDropInteraction assetDrop_;
        std::optional<bool> gridOverride_;
        std::function<void(EditorWorkspaceViewCommandData &)> offerAgentViewportReview_;
    };
}  // namespace Horo::Editor
