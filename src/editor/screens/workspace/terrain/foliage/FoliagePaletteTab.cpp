#include "FoliagePaletteTab.h"

#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/terrain/TerrainWorkspacePresentation.h"
#include "editor/screens/workspace/terrain/TerrainToolSelection.h"
#include "editor/screens/workspace/terrain/document/TerrainDocumentHost.h"
#include "editor/screens/workspace/terrain/foliage/FoliagePaletteView.h"

#include <memory>
#include <optional>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Publishes the exact displayed document and source binding in the workspace tool route. */
        void Emit(const TerrainDocumentView &document, EditorWorkspaceViewCommandData &command, TerrainToolAction action,
                  std::optional<Terrain::FoliageAuthoringDefinitionReference> type = {}) {
            auto intent = std::make_shared<TerrainToolCommand>();
            intent->action = action;
            intent->document = document;
            intent->foliageType = std::move(type);
            command.command = EditorWorkspaceViewCommand::TerrainTool;
            command.terrainTool = std::move(intent);
        }
    }  // namespace

    /** @copydoc FoliagePaletteTab::FoliagePaletteTab */
    FoliagePaletteTab::FoliagePaletteTab() : IWorkspacePanel(kFoliagePaletteText) {}

    /** @copydoc FoliagePaletteTab::DrawIcon */
    void FoliagePaletteTab::DrawIcon(ImDrawList *draw, const ImVec2 &position, const ImVec2 &size, ImU32 color) {
        DrawFoliagePaletteIcon(draw, position, size, color);
    }

    /** @copydoc FoliagePaletteTab::DrawPanel */
    void FoliagePaletteTab::DrawPanel(const ImVec2 &position, const ImVec2 &size, const EditorWorkspaceViewModel &model,
                                      EditorWorkspaceViewCommandData &command, const EditorGuiContext &context) {
        const auto view = ProjectTerrainWorkspace(model);
        const auto &selection = view.terrain.terrainToolSelection;
        const auto &paletteDocument = view.terrain.terrainPaletteDocument;
        const auto document = paletteDocument && selection ? std::optional{paletteDocument->View()} : std::nullopt;
        const bool current = document && !document->closed && selection->document == document->instance;
        const FoliagePaletteFrame frame{
            .palette = current ? &selection->palette : nullptr,
            .canEdit = view.editingAllowed,
            .canCreate = view.editingAllowed && view.terrain.terrainAssetCreationAvailable,
        };
        const auto intent = DrawFoliagePalette(position, size, frame, context);
        if (!current)
            return;
        switch (intent.action) {
            case FoliagePaletteAction::None:
                break;
            case FoliagePaletteAction::Refresh:
                Emit(*document, command, TerrainToolAction::RefreshFoliage);
                break;
            case FoliagePaletteAction::ChooseType:
                Emit(*document, command, TerrainToolAction::ChooseFoliage, intent.type->source);
                break;
            case FoliagePaletteAction::CreateType:
                command.command = EditorWorkspaceViewCommand::CreateTerrainFoliageType;
                command.documentInstance = document->instance;
                break;
            case FoliagePaletteAction::CreateLayers:
                command.command = EditorWorkspaceViewCommand::CreateTerrainLayerSet;
                command.documentInstance = document->instance;
                break;
        }
    }
}  // namespace Horo::Editor
