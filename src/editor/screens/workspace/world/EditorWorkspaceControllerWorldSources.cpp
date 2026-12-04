#include "Horo/Editor/PartitionedWorldWorkspace.h"
#include "editor/screens/workspace/world/WorldWorkspacePresentation.h"
#include "Horo/Editor/WorldStreamingPreview.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/viewport/WorldSourceToolCommand.h"
#include "EditorPlayState.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Publishes the submitted draft under the next canonical source identity. */
        Result<PartitionedWorldSnapshotLease> CreateSource(PartitionedWorldWorkspace &owner, const WorldSourceToolCommand &request,
                                                           std::uint64_t &nextId) {
            if (nextId == 0)
                return Result<PartitionedWorldSnapshotLease>::Failure(MakeError(WorldDocumentErrors::Exhausted));
            if (!request.draft)
                return Result<PartitionedWorldSnapshotLease>::Failure(MakeError(WorldDocumentErrors::Invalid));
            const auto id = WorldStreaming::StreamingSourceId::Create(nextId).Value();
            auto source = *request.draft;
            source.id = id;
            auto result = owner.EditSource({request.expected, id, std::move(source)});
            if (result.HasValue())
                nextId = nextId == std::numeric_limits<std::uint64_t>::max() ? 0 : nextId + 1;
            return result;
        }

        /** @brief Executes an existing source/history intent without manufacturing a missing value or identity. */
        Result<PartitionedWorldSnapshotLease> ExecuteExistingSource(PartitionedWorldWorkspace &owner,
                                                                    const WorldSourceToolCommand &request) {
            using enum WorldSourceToolAction;
            switch (request.action) {
                case Edit:
                    if (request.draft)
                        return owner.EditSource({request.expected, request.source, *request.draft});
                    return Result<PartitionedWorldSnapshotLease>::Failure(MakeError(WorldDocumentErrors::Invalid));
                case Remove:
                    return owner.EditSource({request.expected, request.source, std::nullopt});
                case Undo:
                case Redo:
                    return owner.ReplaySources(request.expected, request.action == Redo);
                default:
                    return Result<PartitionedWorldSnapshotLease>::Failure(MakeError(WorldDocumentErrors::Unsupported));
            }
        }
    }  // namespace

    /** @copydoc EditorWorkspaceController::DetachWorldSourceOwner */
    void EditorWorkspaceController::DetachWorldSourceOwner() noexcept {
        StopWorldStreamingPreview();
        auto &presentation = m_viewModel->World();
        presentation.streamingPreview.reset();
        presentation.streamingPreviewError.reset();
        if (m_streamingPreview)
            m_streamingPreview->ClearPresentation();
        m_partitionedWorld = nullptr;
        presentation.viewport = {};
        presentation.sourceError.reset();
        presentation.document.reset();
        presentation.browser.reset();
        presentation.documentSource.clear();
    }

    /** @copydoc EditorWorkspaceController::SetWorldViewportBinding(const WorldViewportBinding &) */
    Result<void> EditorWorkspaceController::SetWorldViewportBinding(const WorldViewportBinding &binding) {
        if (!m_partitionedWorld)
            return Result<void>::Failure(MakeError(WorldDocumentErrors::Lifecycle));
        return SetWorldViewportBinding(*m_partitionedWorld, binding);
    }

    /** @copydoc EditorWorkspaceController::SetWorldViewportBinding(PartitionedWorldWorkspace &, const WorldViewportBinding &) */
    Result<void> EditorWorkspaceController::SetWorldViewportBinding(PartitionedWorldWorkspace &canonicalOwner,
                                                                    const WorldViewportBinding &binding) {
        if (m_partitionedWorld && m_partitionedWorld != &canonicalOwner)
            return Result<void>::Failure(MakeError(WorldDocumentErrors::Conflict));
        if (!binding.snapshot || binding.viewRevision == 0)
            return Result<void>::Failure(MakeError(WorldDocumentErrors::Lifecycle));
        const auto current = canonicalOwner.Snapshot();
        if (current.HasError())
            return Result<void>::Failure(current.ErrorValue());
        const auto &previous = m_viewModel->World().viewport;
        if (const bool replaced =
                previous.viewRevision != 0 && (!previous.snapshot || previous.snapshot->fence.owner != binding.snapshot->fence.owner ||
                                               previous.snapshot->fence.generation != binding.snapshot->fence.generation);
            binding.snapshot != current.Value() || binding.viewRevision < previous.viewRevision ||
            (binding.viewRevision == previous.viewRevision && (binding.globalOrigin != previous.globalOrigin || replaced)))
            return Result<void>::Failure(MakeError(WorldDocumentErrors::Stale));
        m_partitionedWorld = &canonicalOwner;
        m_viewModel->World().viewport = binding;
        RefreshWorldSourceProjection();
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::RefreshWorldSourceProjection */
    void EditorWorkspaceController::RefreshWorldSourceProjection() {
        auto &viewport = m_viewModel->World().viewport;
        if (!m_partitionedWorld || viewport.viewRevision == 0) {
            viewport.snapshot.reset();
            return;
        }
        const auto snapshot = m_partitionedWorld->Snapshot();
        if (snapshot.HasError()) {
            viewport.snapshot.reset();
            return;
        }
        if (const auto previous = viewport.snapshot; !previous || previous->fence.owner != snapshot.Value()->fence.owner ||
                                                      previous->fence.generation != snapshot.Value()->fence.generation) {
            viewport.snapshot.reset();
            return;
        }
        viewport.snapshot = snapshot.Value();
        for (const auto &source : snapshot.Value()->document.sources) {
            if (source.id.Value() == std::numeric_limits<std::uint64_t>::max())
                m_nextWorldSourceId = 0;
            else if (m_nextWorldSourceId != 0)
                m_nextWorldSourceId = std::max(m_nextWorldSourceId, source.id.Value() + 1);
        }
    }

    /** @copydoc EditorWorkspaceController::ProcessWorldSourceCommand */
    bool EditorWorkspaceController::ProcessWorldSourceCommand(const EditorWorkspaceViewCommandData &command) {
        if (command.command != EditorWorkspaceViewCommand::WorldSourceTool)
            return false;
        if (!m_partitionedWorld || !m_viewModel->World().viewport.snapshot || !command.worldSource ||
            m_viewModel->playState != EditorPlayState::Idle) {
            m_viewModel->World().sourceError = MakeError(WorldDocumentErrors::Lifecycle);
            return true;
        }
        const auto &request = *command.worldSource;
        if (request.viewRevision == 0 || request.viewRevision != m_viewModel->World().viewport.viewRevision ||
            request.globalOrigin != m_viewModel->World().viewport.globalOrigin) {
            m_viewModel->World().sourceError = MakeError(WorldDocumentErrors::Stale);
            return true;
        }
        const auto result = request.action == WorldSourceToolAction::Create
                                ? CreateSource(*m_partitionedWorld, request, m_nextWorldSourceId)
                                : ExecuteExistingSource(*m_partitionedWorld, request);
        m_viewModel->World().sourceError = result.HasError() ? std::optional<Error>{result.ErrorValue()} : std::nullopt;
        RefreshWorldSourceProjection();
        return true;
    }
}  // namespace Horo::Editor
