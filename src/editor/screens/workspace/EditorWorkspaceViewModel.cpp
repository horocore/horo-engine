#include "EditorWorkspaceViewModel.h"
#include "EditorWorkspaceActiveDocument.h"

#include "Horo/Editor/NavigationDefinitionSnapshot.h"
#include "Horo/Editor/PhysicsInspectorTypes.h"
#include "Horo/Editor/SequenceDocument.h"
#include "Horo/Editor/WorkspacePanelPresentation.h"
#include "Horo/Gameplay/BehaviorDescriptor.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/core/workspace/WorkspaceDockLayoutState.h"
#include "editor/gameplay/EditorPlayInspection.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardWorkspaceDocument.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocument.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionTaskPaletteTypes.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryWorkspaceDocument.h"
#include "editor/screens/workspace/pcg/PCGWorkspaceTypes.h"
#include "editor/screens/workspace/sequence/SequenceWorkspaceDocument.h"
#include "editor/screens/workspace/source/SourceWorkspacePresentation.h"
#include "editor/screens/workspace/terrain/document/TerrainDocumentHost.h"
#include "editor/screens/workspace/ui_canvas/UiCanvasWorkspaceDocument.h"

#include <algorithm>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Resolves the focused instance without retaining or copying any feature publication. */
        template <typename Range, typename Identity>
        const auto *FindActive(const EditorWorkspaceViewModel &view, const Range &documents, Identity identity) {
            const auto active = view.ActiveDocument();
            const auto found = active ? std::ranges::find(documents, *active, identity) : documents.end();
            return found == documents.end() ? nullptr : &*found;
        }
    }  // namespace

    struct EditorWorkspaceViewModel::PresentationData final {
        WorkspacePanelPresentation panels;
        WorkspaceDockLayoutState dock;
        SourceWorkspacePresentation source;
    };

    EditorWorkspaceViewModel::PresentationStorage::PresentationStorage() : value(std::make_unique<PresentationData>()) {}
    EditorWorkspaceViewModel::PresentationStorage::~PresentationStorage() = default;

    EditorWorkspaceViewModel::PresentationStorage::PresentationStorage(const PresentationStorage &other)
        : value(std::make_unique<PresentationData>(*other.value)) {}

    EditorWorkspaceViewModel::PresentationStorage::PresentationStorage(PresentationStorage &&other)
        : value(std::make_unique<PresentationData>(std::move(*other.value))) {}

    EditorWorkspaceViewModel::PresentationStorage &
    EditorWorkspaceViewModel::PresentationStorage::operator=(const PresentationStorage &other) {
        *value = *other.value;
        return *this;
    }

    EditorWorkspaceViewModel::PresentationStorage &EditorWorkspaceViewModel::PresentationStorage::operator=(PresentationStorage &&other) {
        *value = std::move(*other.value);
        return *this;
    }

    // Complete feature projections at their owner while keeping value-copy semantics for consumers.
    EditorWorkspaceViewModel::EditorWorkspaceViewModel() = default;
    EditorWorkspaceViewModel::~EditorWorkspaceViewModel() = default;
    EditorWorkspaceViewModel::EditorWorkspaceViewModel(const EditorWorkspaceViewModel &) = default;
    EditorWorkspaceViewModel::EditorWorkspaceViewModel(EditorWorkspaceViewModel &&) = default;
    EditorWorkspaceViewModel &EditorWorkspaceViewModel::operator=(const EditorWorkspaceViewModel &) = default;
    EditorWorkspaceViewModel &EditorWorkspaceViewModel::operator=(EditorWorkspaceViewModel &&) = default;

    /** @copydoc EditorWorkspaceViewModel::Source */
    SourceWorkspacePresentation &EditorWorkspaceViewModel::Source() noexcept {
        return m_presentation.value->source;
    }

    /** @copydoc EditorWorkspaceViewModel::Source */
    const SourceWorkspacePresentation &EditorWorkspaceViewModel::Source() const noexcept {
        return m_presentation.value->source;
    }

    /** @copydoc EditorWorkspaceViewModel::ActiveDocument */
    std::optional<DocumentInstanceId> EditorWorkspaceViewModel::ActiveDocument() const noexcept {
        return m_presentation.value->panels.ActiveDocument();
    }

    /** @copydoc EditorWorkspaceViewModel::DocumentTabs */
    std::span<const WorkspaceDocumentTab> EditorWorkspaceViewModel::DocumentTabs() const noexcept {
        return m_presentation.value->panels.DocumentTabs();
    }

    /** @copydoc EditorWorkspaceViewModel::Layout */
    const WorkspaceLayout &EditorWorkspaceViewModel::Layout() const noexcept {
        return m_presentation.value->panels.Layout();
    }

    /** @copydoc EditorWorkspaceViewModel::PanelPresentation */
    WorkspacePanelPresentation &EditorWorkspaceViewModel::PanelPresentation() noexcept {
        return m_presentation.value->panels;
    }

    /** @copydoc EditorWorkspaceViewModel::DockLayout */
    WorkspaceDockLayoutState &EditorWorkspaceViewModel::DockLayout() noexcept {
        return m_presentation.value->dock;
    }

    /** @copydoc EditorWorkspaceViewModel::DockLayout */
    const WorkspaceDockLayoutState &EditorWorkspaceViewModel::DockLayout() const noexcept {
        return m_presentation.value->dock;
    }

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
