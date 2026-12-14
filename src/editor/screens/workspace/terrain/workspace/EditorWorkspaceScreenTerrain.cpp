#include "../../EditorWorkspaceController.h"
#include "../../EditorWorkspaceScreen.h"
#include "../document/TerrainDocumentHost.h"
#include "Horo/Application/TerrainAuthoringAssets.h"
#include "Horo/Editor/EditorModalHost.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Terrain/TerrainSourceImport.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/terrain/TerrainWorkspacePresentation.h"
#include "editor/screens/workspace/terrain/assets/TerrainAssetCreationModal.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace Horo::Editor::WorkspaceScreenDetail {
    /** @brief Freeze the selected document and actual resource choices for one exclusive creation modal. */
    void EditorWorkspaceScreen::OpenTerrainAssetCreationModal(const EditorWorkspaceViewCommandData &command) {
        if (!command.documentInstance || !controller_)
            return;
        const auto &terrain = ProjectTerrainWorkspace(controller_->ViewModel()).terrain;
        const auto found = std::ranges::find_if(terrain.terrainDocuments, [&](const auto &document) {
            return document->Identity().instance == *command.documentInstance;
        });
        if (found == terrain.terrainDocuments.end() || !terrain.terrainAssetCreationAvailable)
            return;
        const auto captured = (*found)->View();
        auto choices = controller_->CaptureTerrainAssetChoices();
        if (choices.HasError()) {
            LOG_WARN("editor.terrain", "%s", choices.ErrorValue().message.c_str());
            return;
        }
        const bool layerSet = command.command == EditorWorkspaceViewCommand::CreateTerrainLayerSet;
        const auto mode = layerSet ? TerrainAssetCreationMode::LayerSet : TerrainAssetCreationMode::FoliageType;
        const auto kind = layerSet ? Application::TerrainAuthoringAssetKind::LayerSet : Application::TerrainAuthoringAssetKind::FoliageType;
        const auto &root = controller_->ProjectRoot();
        auto opened = modalHost_.OpenRoot(
            std::make_unique<TerrainAssetCreationModal>(context_, mode, root, std::move(choices).Value(),
                                                        [controller = controller_.get(), captured, root, kind,
                                                         lifetime = std::weak_ptr<const void>{workspaceControllerLifetime_}](
                                                            TerrainAssetCreationDraft draft) {
            using Return = Result<TerrainAssetCreationResult>;
            if (lifetime.expired())
                return Return::Failure(MakeError(TerrainEditErrors::Closed));
            auto created = controller->CreateTerrainAsset(captured, {root, std::move(draft.destination), kind, std::move(draft.materials),
                                                                     std::move(draft.foliage)});
            if (created.HasError())
                return Return::Failure(created.ErrorValue());
            const auto &outcome = *created.Value();
            const auto status = outcome.publication.status;
            TerrainAssetCreationResult result{
                .publicationObserved = status == Application::ProjectAssetImportStatus::Published ||
                                       status == Application::ProjectAssetImportStatus::ReconciliationRequired,
                .failure = outcome.failure,
            };
            if (!result.failure && !outcome.publication.registryPublished)
                result.failure = MakeError(Terrain::TerrainSourceErrors::RevisionStale);
            return Return::Success(std::move(result));
        }));
        if (opened.HasError())
            LOG_WARN("editor.terrain", "%s", opened.ErrorValue().message.c_str());
    }
}  // namespace Horo::Editor::WorkspaceScreenDetail
