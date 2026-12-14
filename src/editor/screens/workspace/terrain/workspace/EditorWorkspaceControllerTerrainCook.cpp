#include "../../EditorWorkspaceController.h"
#include "../document/TerrainDocumentHost.h"
#include "EditorWorkspaceTerrainAuthoringState.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/terrain/TerrainWorkspacePresentation.h"

#include <algorithm>
#include <limits>
#include <type_traits>

namespace Horo::Editor {
    namespace {
        /** @brief Compare logical document currentness without disk I/O or live worker access. */
        bool SameCookSource(const TerrainDocumentView &view, const Application::TerrainAuthoringCookFence &fence) {
            return view.HasCookableSource() && view.workspace == fence.workspace && view.fence.session == fence.session &&
                   view.fence.dataset == fence.dataset && view.fence.expectedRevision == fence.source &&
                   view.fence.capabilityRevision == fence.capability;
        }
    }  // namespace

    /** @copydoc EditorWorkspaceController::EnsureTerrainCook */
    Result<void> EditorWorkspaceController::EnsureTerrainCook(const std::filesystem::path &root) {
        auto &terrain = *m_terrainAuthoring;
        if (terrain.cookSession)
            return Result<void>::Success();
        if (!terrain.cookFactory || !*terrain.cookFactory)
            return Result<void>::Failure(MakeError(TerrainEditErrors::CapabilityUnavailable));
        try {
            auto composed = (*terrain.cookFactory)(root);
            if (composed.HasError())
                return Result<void>::Failure(composed.ErrorValue());
            if (!composed.Value().host)
                return Result<void>::Failure(MakeError(TerrainEditErrors::CapabilityUnavailable));
            terrain.cookSession.emplace(std::move(composed).Value());
            return Result<void>::Success();
        } catch (...) {
            return Result<void>::Failure(MakeError(Application::TerrainAuthoringCookErrors::Failed));
        }
    }

    /** @copydoc EditorWorkspaceController::StartTerrainCook */
    Result<void> EditorWorkspaceController::StartTerrainCook(TerrainDocumentHost &document, const TerrainToolCommand &intent) {
        if (m_viewModel->Terrain().terrainCookEpoch == std::numeric_limits<std::uint64_t>::max())
            return Result<void>::Failure(MakeError(TerrainEditErrors::Exhausted));
        auto saved = document.CaptureSavedSource(intent.document.fence);
        if (saved.HasError())
            return Result<void>::Failure(saved.ErrorValue());
        if (auto composed = EnsureTerrainCook(saved.Value().root); composed.HasError())
            return composed;
        auto &terrain = *m_terrainAuthoring;
        const auto &session = *terrain.cookSession;
        const auto &capture = saved.Value();
        Application::TerrainAuthoringCookFence fence{capture.workspace,
                                                     capture.fence.session,
                                                     capture.fence.dataset,
                                                     capture.fence.expectedRevision,
                                                     capture.fence.capabilityRevision,
                                                     capture.sourceDigest,
                                                     capture.layerDigest};
        Application::TerrainAuthoringCookRequest request{capture.root, session.cookedRoot,     capture.asset,
                                                         fence,        capture.metadataDigest, session.profile};
        auto receipt =
            std::make_shared<Application::TerrainAuthoringCookCompletion>(fence, Result<Assets::AssetCookReport>::Failure(MakeError(
                                                                                     Application::TerrainAuthoringCookErrors::Failed)));
        if (auto started = session.host->Start(std::move(request)); started.HasError())
            return started;
        terrain.cookReceipt = std::move(receipt);
        terrain.cookFence = fence;
        terrain.cookDocument = intent.document.instance;
        terrain.cookAdoption = true;
        terrain.cookRegistry = m_assetRegistry.Revision();
        ++m_viewModel->Terrain().terrainCookEpoch;
        m_viewModel->Terrain().terrainCookRunning = true;
        m_viewModel->Terrain().terrainCookCurrent = false;
        m_viewModel->Terrain().terrainCookDocument = intent.document.instance;
        m_viewModel->Terrain().terrainCookOutcome.reset();
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::ExecuteTerrainCook */
    Result<void> EditorWorkspaceController::ExecuteTerrainCook(TerrainDocumentHost &document, const TerrainToolCommand &intent) {
        if (intent.action == TerrainToolAction::Cook)
            return StartTerrainCook(document, intent);
        if (intent.cookEpoch != m_viewModel->Terrain().terrainCookEpoch)
            return Result<void>::Failure(MakeError(TerrainEditErrors::StaleRevision));
        CancelTerrainCook(m_terrainAuthoring->cookDocument);
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::CancelTerrainCook */
    void EditorWorkspaceController::CancelTerrainCook(DocumentInstanceId instance) noexcept {
        auto &terrain = *m_terrainAuthoring;
        if (!terrain.cookSession || terrain.cookDocument != instance)
            return;
        terrain.cookAdoption = false;
        m_viewModel->Terrain().terrainCookCurrent = false;
        terrain.cookSession->host->Cancel();
    }

    /** @copydoc EditorWorkspaceController::RevalidateTerrainCook */
    void EditorWorkspaceController::RevalidateTerrainCook(DocumentInstanceId instance) {
        const auto &terrain = *m_terrainAuthoring;
        if (terrain.cookDocument == instance && terrain.cookAdoption && !TerrainCookFenceMatches())
            CancelTerrainCook(instance);
    }

    /** @copydoc EditorWorkspaceController::TerrainCookFenceMatches */
    bool EditorWorkspaceController::TerrainCookFenceMatches() const {
        const auto &terrain = *m_terrainAuthoring;
        if (!terrain.cookFence || m_assetRegistry.Revision() != terrain.cookRegistry)
            return false;
        const auto found = std::ranges::find_if(m_terrainDocuments, [instance = terrain.cookDocument](const auto &document) {
            return document->Identity().instance == instance;
        });
        if (found == m_terrainDocuments.end())
            return false;
        return SameCookSource((*found)->View(), *terrain.cookFence);
    }

    /** @copydoc EditorWorkspaceController::UpdateTerrainCook */
    void EditorWorkspaceController::UpdateTerrainCook() {
        auto &terrain = *m_terrainAuthoring;
        if (!terrain.cookSession)
            return;
        if (terrain.cookAdoption && !TerrainCookFenceMatches())
            CancelTerrainCook(terrain.cookDocument);
        auto completed = terrain.cookSession->host->Poll();
        m_viewModel->Terrain().terrainCookRunning = terrain.cookSession->host->IsRunning();
        if (!completed)
            return;
        static_assert(std::is_nothrow_move_assignable_v<Application::TerrainAuthoringCookCompletion>);
        *terrain.cookReceipt = std::move(*completed);
        m_viewModel->Terrain().terrainCookOutcome = terrain.cookReceipt;
        m_viewModel->Terrain().terrainCookCurrent = terrain.cookAdoption && TerrainCookFenceMatches() &&
                                                    terrain.cookReceipt->fence == *terrain.cookFence &&
                                                    terrain.cookReceipt->result.HasValue();
    }

    /** @copydoc EditorWorkspaceController::ShutdownTerrainCook */
    void EditorWorkspaceController::ShutdownTerrainCook() noexcept {
        auto &terrain = *m_terrainAuthoring;
        if (!terrain.cookSession)
            return;
        terrain.cookAdoption = false;
        terrain.cookSession->host->Retire();
        terrain.cookSession->host->Drain();
        if (auto completed = terrain.cookSession->host->Poll()) {
            *terrain.cookReceipt = std::move(*completed);
            m_viewModel->Terrain().terrainCookOutcome = terrain.cookReceipt;
        }
        m_viewModel->Terrain().terrainCookRunning = false;
        m_viewModel->Terrain().terrainCookCurrent = false;
        terrain.cookSession.reset();
    }
}  // namespace Horo::Editor
