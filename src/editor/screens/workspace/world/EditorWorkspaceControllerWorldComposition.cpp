#include "Horo/Editor/PartitionedWorldWorkspace.h"
#include "Horo/Platform/ProjectReadFiles.h"
#include "editor/document/WorldLayerIntent.h"
#include "editor/project_model/EditorWorldSelection.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/world/WorldWorkspacePresentation.h"

#include <algorithm>
#include <chrono>
#include <limits>

namespace Horo::Editor {
    /** @copydoc EditorWorkspaceController::WorldDocuments */
    PartitionedWorldWorkspace &EditorWorkspaceController::WorldDocuments() noexcept {
        return *m_worldDocuments;
    }

    /** @copydoc EditorWorkspaceController::WorldDocuments */
    const PartitionedWorldWorkspace &EditorWorkspaceController::WorldDocuments() const noexcept {
        return *m_worldDocuments;
    }

    /** @copydoc EditorWorkspaceController::SelectWorldObjects */
    Result<PartitionedWorldSnapshotLease> EditorWorkspaceController::SelectWorldObjects(
        const std::span<const WorldStreaming::WorldAuthoringObjectAddress> objects,
        const std::optional<WorldStreaming::WorldAuthoringObjectAddress> &primary, const WorldDocumentFence &expected) {
        return PublishWorldSelection(WorldDocuments(), m_dataBus, objects, primary, expected);
    }

    /** @copydoc EditorWorkspaceController::HasDirtyWorldDocuments */
    bool EditorWorkspaceController::HasDirtyWorldDocuments() const {
        const auto snapshot = WorldDocuments().Snapshot();
        return snapshot.HasValue() && snapshot.Value()->dirty;
    }

    /** @copydoc EditorWorkspaceController::ApplyWorldLayerIntent */
    Result<PartitionedWorldSnapshotLease> EditorWorkspaceController::ApplyWorldLayerIntent(const WorldLayerIntent &intent) {
        using enum WorldLayerAction;
        switch (intent.action) {
            case Execute:
                if (!intent.command)
                    return Result<PartitionedWorldSnapshotLease>::Failure(MakeError(WorldDocumentErrors::Invalid));
                return WorldDocuments().ExecuteLayerCommand(*intent.command, intent.expected);
            case Undo:
            case Redo:
                return WorldDocuments().ReplayLayerCommand(intent.action == Redo, intent.expected);
            default:
                return Result<PartitionedWorldSnapshotLease>::Failure(MakeError(WorldDocumentErrors::Unsupported));
        }
    }

    /** @copydoc EditorWorkspaceController::RefreshWorldDocumentProjection */
    void EditorWorkspaceController::RefreshWorldDocumentProjection(const bool forceQuery) {
        auto &world = m_partitionedWorld ? *m_partitionedWorld : WorldDocuments();
        auto &presentation = m_viewModel->World();
        const auto current = world.Snapshot();
        const auto lease = current.HasValue() ? current.Value() : PartitionedWorldSnapshotLease{};
        if (presentation.viewport.snapshot != lease)
            RefreshWorldSourceProjection();
        ServiceWorldStreamingPreview();
        RefreshWorldStreamingPreview();
        if (!forceQuery && presentation.document == lease)
            return;
        if (static_cast<bool>(presentation.document) != static_cast<bool>(lease))
            InvalidateAgentSceneSelection();
        else if (presentation.document != lease)
            InvalidateAgentViewport();
        presentation.document = lease;
        presentation.browser.reset();
        if (!lease) {
            presentation.viewport.snapshot.reset();
            return;
        }
        auto &query = presentation.browserQuery;
        if (query.layer && std::ranges::none_of(lease->document.layers, [&](const auto &layer) {
            return layer.id == *query.layer;
        }))
            query.layer.reset();
        const auto browser = world.Browse(query, lease->fence);
        if (browser.HasValue()) {
            presentation.browser = browser.Value();
            presentation.documentError.reset();
        } else {
            presentation.documentError = browser.ErrorValue();
        }
    }

    /** @copydoc EditorWorkspaceController::OpenWorldCompositionSource */
    Result<void> EditorWorkspaceController::OpenWorldCompositionSource(const std::string_view relativePath,
                                                                       const std::optional<WorldDocumentFence> expected) {
        if (m_partitionedWorld && m_partitionedWorld != &WorldDocuments())
            return Result<void>::Failure(MakeError(WorldDocumentErrors::Conflict));
        if (m_viewModel->World().viewport.viewRevision == std::numeric_limits<std::uint64_t>::max())
            return Result<void>::Failure(MakeError(WorldDocumentErrors::Exhausted));
        if (!relativePath.ends_with(".horoworld") || !Platform::IsSafeProjectReadPath(relativePath))
            return Result<void>::Failure(MakeError(WorldDocumentErrors::Invalid));
        const auto current = WorldDocuments().Snapshot();
        if ((current.HasValue() && (!expected || *expected != current.Value()->fence)) || (current.HasError() && expected))
            return Result<void>::Failure(MakeError(WorldDocumentErrors::Stale));
        const std::string path{relativePath};
        if (!m_worldSourceFiles)
            return Result<void>::Failure(MakeError(WorldDocumentErrors::Lifecycle));
        const Platform::ProjectReadContext context{.projectIdentity = m_workspaceSession.ToString(),
                                                   .projectGeneration = 1,
                                                   .deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5)};
        const auto source =
            m_worldSourceFiles->SourceText(relativePath, context,
                                           {.maximumFileBytes = 8 * 1024 * 1024, .maximumDuration = std::chrono::milliseconds(5000)});
        if (source.HasError())
            return Result<void>::Failure(source.ErrorValue());
        auto decoded = DecodePartitionedWorldDocument(*source.Value().text);
        if (decoded.HasError())
            return Result<void>::Failure(decoded.ErrorValue());
        const auto opened = expected ? WorldDocuments().Replace(decoded.Value(), *expected) : WorldDocuments().Open(decoded.Value());
        if (opened.HasError())
            return Result<void>::Failure(opened.ErrorValue());
        const auto bound = SetWorldViewportBinding(WorldDocuments(), {opened.Value(), decoded.Value().settings.grid.Origin(),
                                                                      m_viewModel->World().viewport.viewRevision + 1});
        HORO_INVARIANT_MSG(bound.HasValue(), "World source admission and view binding must use the same canonical owner.");
        m_viewModel->World().documentSource = path;
        m_viewModel->World().browserQuery.layer.reset();
        RefreshWorldDocumentProjection(true);
        EditorWorkspaceViewCommandData focus;
        focus.command = EditorWorkspaceViewCommand::ChangeActivePanel;
        focus.targetIndex = static_cast<int>(WorkspaceDockArea::Document);
        focus.stringPayload = "horo.world_composition";
        static_cast<void>(ProcessActivePanelCommand(focus));
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::OpenWorldCompositionSourceFromBrowser */
    Result<void> EditorWorkspaceController::OpenWorldCompositionSourceFromBrowser(const std::string_view relativePath) {
        const auto current = WorldDocuments().Snapshot();
        return OpenWorldCompositionSource(relativePath, current.HasValue() ? std::optional{current.Value()->fence} : std::nullopt);
    }

    /** @copydoc EditorWorkspaceController::ProcessWorldLayerRequest */
    void EditorWorkspaceController::ProcessWorldLayerRequest(const WorldLayerIntent *intent) {
        const auto result = intent ? ApplyWorldLayerIntent(*intent)
                                   : Result<PartitionedWorldSnapshotLease>::Failure(MakeError(WorldDocumentErrors::Invalid));
        m_viewModel->World().layerFailure = result.HasError() ? std::optional{result.ErrorValue()} : std::nullopt;
        RefreshWorldDocumentProjection();
    }

    /** @copydoc EditorWorkspaceController::ProcessWorldCompositionCommand */
    bool EditorWorkspaceController::ProcessWorldCompositionCommand(const EditorWorkspaceViewCommandData &command) {
        if (command.command == EditorWorkspaceViewCommand::OpenWorldCompositionSource) {
            const auto opened = command.stringPayload ? OpenWorldCompositionSource(*command.stringPayload, command.worldDocumentFence)
                                                      : Result<void>::Failure(MakeError(WorldDocumentErrors::Invalid));
            if (opened.HasError())
                m_viewModel->World().documentError = opened.ErrorValue();
            return true;
        }
        if (command.command != EditorWorkspaceViewCommand::QueryWorldComposition &&
            command.command != EditorWorkspaceViewCommand::CloseWorldComposition)
            return false;
        auto &world = m_partitionedWorld ? *m_partitionedWorld : WorldDocuments();
        const auto current = world.Snapshot();
        if (current.HasError() || !command.worldDocumentFence || current.Value()->fence != *command.worldDocumentFence) {
            m_viewModel->World().documentError = MakeError(WorldDocumentErrors::Stale);
            return true;
        }
        if (command.command == EditorWorkspaceViewCommand::CloseWorldComposition) {
            const auto closed = world.Close(*command.worldDocumentFence);
            if (closed.HasError())
                m_viewModel->World().documentError = closed.ErrorValue();
            else {
                m_viewModel->World().documentSource.clear();
                m_viewModel->World().documentError.reset();
            }
            RefreshWorldDocumentProjection();
            return true;
        }
        const auto queried = command.worldBrowserQuery ? world.Browse(*command.worldBrowserQuery, *command.worldDocumentFence)
                                                       : Result<WorldBrowserSnapshot>::Failure(MakeError(WorldDocumentErrors::Invalid));
        if (queried.HasError()) {
            m_viewModel->World().documentError = queried.ErrorValue();
            return true;
        }
        m_viewModel->World().browserQuery = *command.worldBrowserQuery;
        m_viewModel->World().browser = queried.Value();
        m_viewModel->World().documentError.reset();
        return true;
    }
}  // namespace Horo::Editor
