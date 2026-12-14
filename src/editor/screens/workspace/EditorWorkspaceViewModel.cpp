#include "EditorWorkspaceViewModel.h"

#include "EditorPlayState.h"
#include "EditorWorkspaceActiveDocument.h"
#include "Horo/Editor/ColliderPresentation.h"
#include "Horo/Editor/NavigationDefinitionSnapshot.h"
#include "Horo/Editor/SceneTransactionContext.h"
#include "Horo/Editor/SequenceDocument.h"
#include "Horo/Editor/WorkspacePanelPresentation.h"
#include "Horo/Gameplay/BehaviorDescriptor.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyTarget.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/core/workspace/PhysicsInspectorChoices.h"
#include "editor/core/workspace/WorkspaceDockLayoutState.h"
#include "editor/project_model/EditorTransformTool.h"
#include "editor/screens/workspace/ai/WorkspaceAiPresentation.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardWorkspaceDocument.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocument.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionTaskPaletteTypes.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryChannelChoice.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryWorkspaceDocument.h"
#include "editor/screens/workspace/assets/AssetSceneDropFence.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserWorkspacePresentation.h"
#include "editor/screens/workspace/extensions/InspectorProviderApproval.h"
#include "editor/screens/workspace/gameplay/PlayWorkspaceInspection.h"
#include "editor/screens/workspace/panels/viewport/ViewportSceneReview.h"
#include "editor/screens/workspace/panels/viewport/visualizers/light/ViewportLightPresentation.h"
#include "editor/screens/workspace/pcg/PCGWorkspaceTypes.h"
#include "editor/screens/workspace/prefab/PrefabApplyRecoveryState.h"
#include "editor/screens/workspace/prefab/document/PrefabDocumentPresentation.h"
#include "editor/screens/workspace/project_settings/WorkspaceAudioPreviewPresentation.h"
#include "editor/screens/workspace/sequence/SequenceWorkspaceDocument.h"
#include "editor/screens/workspace/source/SourceWorkspacePresentation.h"
#include "editor/screens/workspace/terrain/TerrainWorkspacePresentation.h"
#include "editor/screens/workspace/terrain/document/TerrainDocumentHost.h"
#include "editor/screens/workspace/ui_canvas/UiCanvasWorkspaceDocument.h"
#include "editor/screens/workspace/world/WorldWorkspacePresentation.h"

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

    WorkspaceAiPresentation::WorkspaceAiPresentation() = default;
    WorkspaceAiPresentation::~WorkspaceAiPresentation() = default;
    WorkspaceAiPresentation::WorkspaceAiPresentation(const WorkspaceAiPresentation &) = default;
    WorkspaceAiPresentation::WorkspaceAiPresentation(WorkspaceAiPresentation &&) = default;
    WorkspaceAiPresentation &WorkspaceAiPresentation::operator=(const WorkspaceAiPresentation &) = default;
    WorkspaceAiPresentation &WorkspaceAiPresentation::operator=(WorkspaceAiPresentation &&) = default;

    struct EditorWorkspaceViewModel::PresentationData final {
        WorkspacePanelPresentation panels;
        WorkspaceDockLayoutState dock;
        SourceWorkspacePresentation source;
        std::optional<AgentSceneReviewView> sceneReview;
        WorldWorkspacePresentation world;
        ContentBrowserWorkspacePresentation contentBrowser;
        PlayWorkspaceInspection playInspection;
        WorkspaceAudioPreviewPresentation audioPreview;
        AssetSceneDropFence assetDropFence;
        SceneTransactionContext physicsContext;
        std::optional<PrefabHierarchyTarget> prefabSelection;
        WorkspaceAiPresentation ai;
        TerrainWorkspacePresentation terrain;
    };

    EditorWorkspaceViewModel::PresentationStorage::PresentationStorage() : value(std::make_unique<PresentationData>()) {}

    EditorWorkspaceViewModel::PresentationStorage::~PresentationStorage() = default;

    EditorWorkspaceViewModel::PresentationStorage::PresentationStorage(const PresentationStorage &other)
        : value(std::make_unique<PresentationData>(*other.value)) {}

    EditorWorkspaceViewModel::PresentationStorage::PresentationStorage(PresentationStorage &&other)
        : value(std::make_unique<PresentationData>(std::move(*other.value))) {}

    EditorWorkspaceViewModel::PresentationStorage &EditorWorkspaceViewModel::PresentationStorage::operator=(
        const PresentationStorage &other) {
        *value = *other.value;
        return *this;
    }

    EditorWorkspaceViewModel::PresentationStorage &EditorWorkspaceViewModel::PresentationStorage::operator=(PresentationStorage &&other) {
        *value = std::move(*other.value);
        return *this;
    }

    // Complete feature projections at their owner while keeping value-copy semantics for consumers.
    EditorWorkspaceViewModel::EditorWorkspaceViewModel()
        : activeTransformTool(EditorTransformTool::Select), activeTransformSpace(EditorTransformSpace::Local),
          prefabApplyRecoveryNotice(PrefabApplyRecoveryNotice::None), playState(EditorPlayState::Idle),
          playViewSource(EditorPlayViewSource::AuthoredCamera) {}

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

    /** @copydoc EditorWorkspaceViewModel::SceneReview */
    const AgentSceneReviewView *EditorWorkspaceViewModel::SceneReview() const noexcept {
        const auto &review = m_presentation.value->sceneReview;
        return review ? &*review : nullptr;
    }

    /** @copydoc EditorWorkspaceViewModel::EditSceneReview */
    std::optional<AgentSceneReviewView> &EditorWorkspaceViewModel::EditSceneReview() noexcept {
        return m_presentation.value->sceneReview;
    }

    /** @copydoc EditorWorkspaceViewModel::ContentBrowser */
    ContentBrowserWorkspacePresentation &EditorWorkspaceViewModel::ContentBrowser() noexcept {
        return m_presentation.value->contentBrowser;
    }

    /** @copydoc EditorWorkspaceViewModel::ContentBrowser */
    const ContentBrowserWorkspacePresentation &EditorWorkspaceViewModel::ContentBrowser() const noexcept {
        return m_presentation.value->contentBrowser;
    }

    /** @copydoc EditorWorkspaceViewModel::PlayInspection */
    PlayWorkspaceInspection &EditorWorkspaceViewModel::PlayInspection() noexcept {
        return m_presentation.value->playInspection;
    }

    /** @copydoc EditorWorkspaceViewModel::PlayInspection */
    const PlayWorkspaceInspection &EditorWorkspaceViewModel::PlayInspection() const noexcept {
        return m_presentation.value->playInspection;
    }

    /** @copydoc EditorWorkspaceViewModel::AudioPreview */
    WorkspaceAudioPreviewPresentation &EditorWorkspaceViewModel::AudioPreview() noexcept {
        return m_presentation.value->audioPreview;
    }

    /** @copydoc EditorWorkspaceViewModel::AudioPreview */
    const WorkspaceAudioPreviewPresentation &EditorWorkspaceViewModel::AudioPreview() const noexcept {
        return m_presentation.value->audioPreview;
    }

    /** @copydoc EditorWorkspaceViewModel::AssetDropFence */
    AssetSceneDropFence &EditorWorkspaceViewModel::AssetDropFence() noexcept {
        return m_presentation.value->assetDropFence;
    }

    /** @copydoc EditorWorkspaceViewModel::AssetDropFence */
    const AssetSceneDropFence &EditorWorkspaceViewModel::AssetDropFence() const noexcept {
        return m_presentation.value->assetDropFence;
    }

    /** @copydoc EditorWorkspaceViewModel::PhysicsContext */
    SceneTransactionContext &EditorWorkspaceViewModel::PhysicsContext() noexcept {
        return m_presentation.value->physicsContext;
    }

    /** @copydoc EditorWorkspaceViewModel::PhysicsContext */
    const SceneTransactionContext &EditorWorkspaceViewModel::PhysicsContext() const noexcept {
        return m_presentation.value->physicsContext;
    }

    /** @copydoc EditorWorkspaceViewModel::PrefabSelection */
    std::optional<PrefabHierarchyTarget> &EditorWorkspaceViewModel::PrefabSelection() noexcept {
        return m_presentation.value->prefabSelection;
    }

    /** @copydoc EditorWorkspaceViewModel::PrefabSelection */
    const std::optional<PrefabHierarchyTarget> &EditorWorkspaceViewModel::PrefabSelection() const noexcept {
        return m_presentation.value->prefabSelection;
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

    /** @copydoc EditorWorkspaceViewModel::World */
    WorldWorkspacePresentation &EditorWorkspaceViewModel::World() noexcept {
        return m_presentation.value->world;
    }

    /** @copydoc EditorWorkspaceViewModel::World */
    const WorldWorkspacePresentation &EditorWorkspaceViewModel::World() const noexcept {
        return m_presentation.value->world;
    }

    /** @copydoc EditorWorkspaceViewModel::Ai */
    WorkspaceAiPresentation &EditorWorkspaceViewModel::Ai() noexcept {
        return m_presentation.value->ai;
    }

    /** @copydoc EditorWorkspaceViewModel::Ai */
    const WorkspaceAiPresentation &EditorWorkspaceViewModel::Ai() const noexcept {
        return m_presentation.value->ai;
    }

    /** @copydoc EditorWorkspaceViewModel::Terrain */
    TerrainWorkspacePresentation &EditorWorkspaceViewModel::Terrain() noexcept {
        return m_presentation.value->terrain;
    }

    /** @copydoc EditorWorkspaceViewModel::Terrain */
    const TerrainWorkspacePresentation &EditorWorkspaceViewModel::Terrain() const noexcept {
        return m_presentation.value->terrain;
    }

    /** @copydoc ProjectTerrainWorkspace */
    TerrainWorkspaceProjection ProjectTerrainWorkspace(const EditorWorkspaceViewModel &view) noexcept {
        return {view.Terrain(), view.viewportCamera, view.playState == EditorPlayState::Idle};
    }

    /** @copydoc EditorWorkspaceViewModel::HasWorldDocument */
    bool EditorWorkspaceViewModel::HasWorldDocument() const noexcept {
        return static_cast<bool>(World().document);
    }

    /** @copydoc FindActiveBlackboardDocument */
    const BlackboardWorkspaceDocument *FindActiveBlackboardDocument(const EditorWorkspaceViewModel &view) {
        return FindActive(view, view.Ai().blackboardDocuments, [](const auto &document) {
            return document.snapshot.document.instance;
        });
    }

    /** @copydoc FindActiveEnvironmentQueryDocument */
    const EnvironmentQueryWorkspaceDocument *FindActiveEnvironmentQueryDocument(const EditorWorkspaceViewModel &view) {
        return FindActive(view, view.Ai().environmentQueryDocuments, [](const auto &document) {
            return document.identity.instance;
        });
    }

    /** @copydoc FindActiveDecisionGraphDocument */
    const DecisionGraphWorkspaceDocument *FindActiveDecisionGraphDocument(const EditorWorkspaceViewModel &view) {
        return FindActive(view, view.Ai().decisionGraphDocuments, [](const auto &document) {
            return document.identity.instance;
        });
    }

    /** @copydoc FindActiveSourceDocument */
    const SourceDocumentSnapshot *FindActiveSourceDocument(const EditorWorkspaceViewModel &view) {
        return FindActive(view, view.Source().documents, [](const auto &document) {
            return document.Identity().instance;
        });
    }

    /** @copydoc FindActiveNavigationDocument */
    ActiveNavigationDocument FindActiveNavigationDocument(const EditorWorkspaceViewModel &view) {
        const auto *tab = FindActive(view, view.navigationDocuments, [](const auto &document) {
            return document.identity.instance;
        });
        return tab ? ActiveNavigationDocument{tab->editor.get(), tab->asset} : ActiveNavigationDocument{};
    }

    /** @copydoc FindActivePCGDocument */
    ActivePCGDocument FindActivePCGDocument(const EditorWorkspaceViewModel &view) {
        return {FindActive(view, view.pcgDocuments,
                           [](const auto &document) {
            return document.snapshot.identity.instance;
        }),
                view.pcgCatalog.get()};
    }

    /** @copydoc FindActivePrefabDocument */
    ActivePrefabDocument FindActivePrefabDocument(const EditorWorkspaceViewModel &view) {
        return {
            .document = FindActive(view, view.prefabDocuments,
                                   [](const auto &document) {
            return document.identity.instance;
        }),
            .recovery = view.prefabRecovery,
            .documentError = view.prefabDocumentError ? &*view.prefabDocumentError : nullptr,
            .postCommitError = view.prefabPostCommitError.has_value(),
            .recoveryAvailable = view.prefabRecoveryAvailable,
        };
    }

    /** @copydoc FindActiveSequenceDocument */
    const SequenceWorkspaceDocument *FindActiveSequenceDocument(const EditorWorkspaceViewModel &view) {
        return FindActive(view, view.sequenceDocuments, [](const auto &document) {
            return document.source->identity.instance;
        });
    }

    /** @copydoc FindActiveTerrainDocument */
    const TerrainDocumentHost *FindActiveTerrainDocument(const EditorWorkspaceViewModel &view) {
        const auto *host = FindActive(view, view.Terrain().terrainDocuments, [](const auto &document) {
            return document->Identity().instance;
        });
        return host ? host->get() : nullptr;
    }

    /** @copydoc FindActiveUiCanvasDocument */
    const UiCanvasWorkspaceDocument *FindActiveUiCanvasDocument(const EditorWorkspaceViewModel &view) {
        return FindActive(view, view.uiCanvasDocuments, [](const auto &document) {
            return document.identity.instance;
        });
    }
}  // namespace Horo::Editor
