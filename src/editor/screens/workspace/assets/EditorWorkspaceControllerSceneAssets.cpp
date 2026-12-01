#include "Horo/Assets/AssetRegistrySnapshot.h"
#include "editor/screens/workspace/viewport/EditorWorkspaceViewportPublication.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Foundation/PathUtils.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/scene/EditorWorkspaceSceneDocumentState.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"

#include <algorithm>
#include <filesystem>

namespace Horo::Editor {

    void EditorWorkspaceController::LoadDocumentAssetMeshes() {
        for (const SceneObjectSnapshot &object : SceneState().document.Objects()) {
            if (!object.meshAsset.has_value())
                continue;
            const Assets::AssetRecord *record = m_assetRegistry.Find(*object.meshAsset);
            if (record == nullptr || record->type.Value() != "core.mesh")
                continue;
            const std::filesystem::path source = Foundation::Paths::Resolve(ProjectRoot(), record->sourcePath).lexically_normal();
            const auto loaded = m_viewportPublication->assetMeshes.Load(record->id, source);
            if (loaded.HasError())
                LOG_WARN("editor.asset", "Unable to load scene mesh asset: %s", loaded.ErrorValue().message.c_str());
        }
    }

    void EditorWorkspaceController::HandleDuplicateObject(const SceneObjectId object) {
        const auto source = std::ranges::find(m_viewModel->objects, object, &SceneObject::id);
        if (source != m_viewModel->objects.end()) {
            HandleDocumentCommandResult(SceneState().commands.Execute(DuplicateSceneObjectCommand{source->id, source->name + " Copy"}),
                                        "Duplicate object");
        }
    }

    void EditorWorkspaceController::HandleDeleteObject(const SceneObjectId object) {
        HandleDeleteSelectedObjects({object});
    }

}  // namespace Horo::Editor
