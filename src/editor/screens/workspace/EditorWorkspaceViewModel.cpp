#include "EditorWorkspaceViewModel.h"
#include "EditorWorkspaceActiveDocument.h"

#include "Horo/Editor/NavigationDefinitionSnapshot.h"
#include "Horo/Editor/PhysicsInspectorTypes.h"
#include "Horo/Editor/SequenceDocument.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/gameplay/EditorPlayInspection.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardWorkspaceDocument.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocument.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionTaskPaletteTypes.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryWorkspaceDocument.h"
#include "editor/screens/workspace/pcg/PCGWorkspaceTypes.h"
#include "editor/screens/workspace/sequence/SequenceWorkspaceDocument.h"
#include "editor/screens/workspace/terrain/document/TerrainDocumentHost.h"
#include "editor/screens/workspace/ui_canvas/UiCanvasWorkspaceDocument.h"
#include "editor/source_editor/HoroScriptAuthoringConfig.h"

#include <algorithm>

namespace Horo::Editor {
    namespace {
        /** @brief Resolves the focused instance without retaining or copying any feature publication. */
        template <typename Range, typename Identity>
        const auto *FindActive(const EditorWorkspaceViewModel &view, const Range &documents, Identity identity) {
            const auto active = view.workspacePanelHost.ActiveDocument();
            const auto found = active ? std::ranges::find(documents, *active, identity) : documents.end();
            return found == documents.end() ? nullptr : &*found;
        }
    }  // namespace

    // Complete feature projections at their owner while keeping value-copy semantics for consumers.
    EditorWorkspaceViewModel::EditorWorkspaceViewModel() = default;
    EditorWorkspaceViewModel::~EditorWorkspaceViewModel() = default;
    EditorWorkspaceViewModel::EditorWorkspaceViewModel(const EditorWorkspaceViewModel &) = default;
    EditorWorkspaceViewModel::EditorWorkspaceViewModel(EditorWorkspaceViewModel &&) = default;
    EditorWorkspaceViewModel &EditorWorkspaceViewModel::operator=(const EditorWorkspaceViewModel &) = default;
    EditorWorkspaceViewModel &EditorWorkspaceViewModel::operator=(EditorWorkspaceViewModel &&) = default;

    /** @copydoc FindActiveBlackboardDocument */
    const BlackboardWorkspaceDocument *FindActiveBlackboardDocument(const EditorWorkspaceViewModel &view) {
        return FindActive(view, view.blackboardDocuments, [](const auto &document) { return document.snapshot.document.instance; });
    }

    /** @copydoc FindActiveNavigationDocument */
    ActiveNavigationDocument FindActiveNavigationDocument(const EditorWorkspaceViewModel &view) {
        const auto *tab = FindActive(view, view.navigationDocuments, [](const auto &document) { return document.identity.instance; });
        return tab ? ActiveNavigationDocument{tab->editor.get(), tab->asset} : ActiveNavigationDocument{};
    }

    /** @copydoc FindActivePCGDocument */
    ActivePCGDocument FindActivePCGDocument(const EditorWorkspaceViewModel &view) {
        return {FindActive(view, view.pcgDocuments, [](const auto &document) { return document.snapshot.identity.instance; }),
                view.pcgCatalog.get()};
    }

    /** @copydoc FindActivePrefabDocument */
    ActivePrefabDocument FindActivePrefabDocument(const EditorWorkspaceViewModel &view) {
        return {
            .document = FindActive(view, view.prefabDocuments, [](const auto &document) { return document.identity.instance; }),
            .recovery = view.prefabRecovery,
            .documentError = view.prefabDocumentError ? &*view.prefabDocumentError : nullptr,
            .postCommitError = view.prefabPostCommitError.has_value(),
            .recoveryAvailable = view.prefabRecoveryAvailable,
        };
    }

    /** @copydoc FindActiveSequenceDocument */
    const SequenceWorkspaceDocument *FindActiveSequenceDocument(const EditorWorkspaceViewModel &view) {
        return FindActive(view, view.sequenceDocuments, [](const auto &document) { return document.source->identity.instance; });
    }

    /** @copydoc FindActiveTerrainDocument */
    const TerrainDocumentHost *FindActiveTerrainDocument(const EditorWorkspaceViewModel &view) {
        const auto *host = FindActive(view, view.terrainDocuments, [](const auto &document) { return document->Identity().instance; });
        return host ? host->get() : nullptr;
    }

    /** @copydoc FindActiveUiCanvasDocument */
    const UiCanvasWorkspaceDocument *FindActiveUiCanvasDocument(const EditorWorkspaceViewModel &view) {
        return FindActive(view, view.uiCanvasDocuments, [](const auto &document) { return document.identity.instance; });
    }
}  // namespace Horo::Editor
