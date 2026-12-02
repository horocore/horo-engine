#include "Horo/Editor/EditorTheme.h"
#include "editor/renderer/EditorViewportRenderer.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "Horo/Application/TerrainAuthoringCookControl.h"
#include "Horo/Assets/AssetSourcePublication.h"
#include "Horo/Editor/EditorUiLayout.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/GuiLiveReload.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/WorkspaceDocumentErrors.h"
#include "../ViewportOverlay.h"
#include "../ViewportPanel.h"
#include "../ViewportSurfacePresentation.h"
#include "editor/screens/workspace/docking/DefaultWorkspacePanelFactories.h"
#include "editor/screens/workspace/terrain/viewport/TerrainViewportTool.h"

#include <algorithm>

namespace Horo::Editor {
    /** @copydoc CreateViewportPanel */
    std::shared_ptr<IWorkspacePanel> CreateViewportPanel() {
        return std::make_shared<ViewportPanel>();
    }

    /** @copydoc ViewportPanel::ViewportPanel */
    ViewportPanel::ViewportPanel() : IWorkspacePanel(kTextScope), terrainTool_(std::make_unique<TerrainViewportTool>()) {}

    /** @copydoc ViewportPanel::~ViewportPanel */
    ViewportPanel::~ViewportPanel() = default;

    /** @copydoc ViewportPanel::DrawTerrainSource */
    bool ViewportPanel::DrawTerrainSource(ImDrawList &draw, const ViewportSurfaceLayout &layout, const EditorWorkspaceViewModel &model,
                                          EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        const auto active = model.ActiveDocument();
        const auto found = std::ranges::find_if(model.terrainDocuments, [&](const auto &document) {
            return document->Identity().instance == active;
        });
        if (found == model.terrainDocuments.end()) {
            terrainTool_->Cancel();
            return false;
        }
        worldSourceTool_.Cancel();
        if (interaction_.IsActive()) {
            interaction_.CancelContribution();
            ConsumePendingInteractionCancellation(command);
        }
        draw.AddRectFilled(layout.origin, {layout.origin.x + layout.width, layout.origin.y + layout.height}, Theme::U32(Theme::Bg1()));
        // This is an isolated first-sample-origin asset preview, never a containing Scene transform or native Terrain fallback.
        RequestViewportExtent(layout.width, layout.height);
        if (!viewportRenderer_ || !viewportRenderer_->IsReady() || layout.width <= 0 || layout.height <= 0) {
            terrainTool_->Cancel();
            DrawViewportMissingRendererMessage(layout.origin, {layout.width, layout.height}, context.localization);
            return true;
        }
        DrawTerrainTool(draw, layout, model, command, context, **found);
        DrawTerrainDocumentError(layout, model, context);
        return true;
    }

    /** @brief Project one exact owner borrow into the typed tool frame and detach at most one released intent. */
    void ViewportPanel::DrawTerrainTool(ImDrawList &draw, const ViewportSurfaceLayout &layout, const EditorWorkspaceViewModel &model,
                                        EditorWorkspaceViewCommandData &command, const EditorGuiContext &context,
                                        const TerrainDocumentHost &document) {
        const bool eligible = ViewportInputEligible() && model.playState == EditorPlayState::Idle;
        const auto instance = document.Identity().instance;
        const auto *selection = model.terrainToolSelection.get();
        if (selection && selection->document != instance)
            selection = nullptr;
        const bool sameCookDocument = model.terrainCookDocument == instance;
        const auto *receipt = sameCookDocument ? model.terrainCookOutcome.get() : nullptr;
        const auto cookOutcome = receipt ? std::optional{TerrainViewportCookOutcome{
                                               receipt->result.HasError() ? &receipt->result.ErrorValue() : nullptr}}
                                         : std::nullopt;
        std::optional<TerrainToolCommand> intent;
        static_cast<void>(
            terrainTool_->Draw({draw,
                                layout.origin,
                                {layout.width, layout.height},
                                model.viewportCamera,
                                viewportRenderer_->ClipDepthRange(),
                                {},
                                document,
                                eligible,
                                selection,
                                model.terrainCookAvailable,
                                model.terrainCookRunning,
                                model.terrainCookCurrent && sameCookDocument,
                                model.terrainAssetCreationAvailable,
                                model.terrainCookEpoch,
                                cookOutcome},
                               intent, context));
        if (intent) {
            command.command = EditorWorkspaceViewCommand::TerrainTool;
            command.terrainTool = std::make_shared<const TerrainToolCommand>(std::move(*intent));
        }
    }

    /** @brief Keep original source failure state visible without coupling diagnostic layout to tool interaction. */
    void ViewportPanel::DrawTerrainDocumentError(const ViewportSurfaceLayout &layout, const EditorWorkspaceViewModel &model,
                                                 const EditorGuiContext &context) const {
        if (model.terrainDocumentError) {
            const auto &code = model.terrainDocumentError->code.Value();
            const char *key = "terrain.tools.failed";
            if (code == GuiLive::HostSymbol<&WorkspaceDocumentErrors::DirtyDocument>().code.Value())
                key = "terrain.tools.dirty_close";
            else if (code == GuiLive::HostSymbol<&Assets::AssetSourceErrors::Conflict>().code.Value())
                key = "terrain.tools.conflict";
            const auto cursor = ImGui::GetCursorScreenPos();
            ImGui::SetCursorScreenPos(
                {layout.origin.x + Ui::ScaledLayoutValue(8), layout.origin.y + layout.height - Ui::ScaledLayoutValue(70)});
            Ui::WrappedText(std::max(1.0F, layout.width - Ui::ScaledLayoutValue(16)), context.localization.Get("editor", key), Theme::Err(),
                            context.theme.fonts);
            ImGui::SetCursorScreenPos(cursor);
        }
    }
}  // namespace Horo::Editor
