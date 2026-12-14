#include "DecisionGraphDocumentFence.h"
#include "EditorWorkspaceDecisionAuthoringState.h"
#include "Horo/AI/DecisionPlanCodec.h"
#include "Horo/Application/DecisionCookErrors.h"
#include "Horo/Assets/AssetCookInputSnapshot.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Assets/AssetSourcePublication.h"
#include "Horo/Editor/DocumentRecoveryService.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Foundation/PathUtils.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/ai/WorkspaceAiPresentation.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardWorkspaceDocument.h"
#include "editor/screens/workspace/ai/blackboard/EditorWorkspaceBlackboardState.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocument.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryWorkspaceDocument.h"
#include "graph/DecisionGraphCanvasModel.h"
#include "graph/DecisionGraphLayout.h"
#include "graph/DecisionGraphLayoutStorage.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <utility>

namespace Horo::Editor {
    namespace {
        constexpr auto RecoveryVersion = std::byte{1};
        constexpr DocumentRecoveryLimits RecoveryLimits{.maximumRecordBytes =
                                                            AI::DecisionCodecLimits{}.maximumBytes + MaximumDecisionLayoutBytes + 4096};
        constexpr std::size_t LegacyDigestOffset = 2;
        constexpr std::size_t LayoutSizeBytes = 8;
        constexpr std::size_t PayloadLengthBytes = 4;

        void AppendRecoveryInteger(std::vector<std::byte> &bytes, const std::uint64_t value, std::size_t width) {
            for (; width > 0; --width)
                bytes.push_back(static_cast<std::byte>((value >> ((width - 1) * 8)) & 0xff));
        }

        std::uint64_t ReadRecoveryInteger(const std::span<const std::byte> bytes) noexcept {
            std::uint64_t value{};
            for (const auto byte : bytes)
                value = (value << 8) | std::to_integer<unsigned>(byte);
            return value;
        }

        /** @brief Exact immutable checkpoint input; safe to retain across an IO job. */
        struct DecisionRecoveryCapture final {
            Assets::AssetId asset;
            DocumentIdentity document;
            Assets::AssetId session;
            std::uint64_t revision;
            Assets::AssetSourceIdentity acceptedSource;
            Assets::AssetSourceIdentity acceptedLayout;
            std::shared_ptr<const AI::DecisionGraphSource> graph;
            std::shared_ptr<const DecisionGraphLayout> layout;
            std::shared_ptr<const DocumentRecoveryRecord> acceptedCheckpoint;
        };

        DecisionRecoveryCapture CaptureDecisionRecovery(const DecisionGraphWorkspaceDocument &document, Assets::AssetId session,
                                                        std::size_t acceptedBytes, Assets::AssetSourceIdentity acceptedLayout,
                                                        std::shared_ptr<const DocumentRecoveryRecord> acceptedCheckpoint) {
            return {document.asset,
                    document.identity,
                    session,
                    document.revision,
                    {true, acceptedBytes, document.source},
                    acceptedLayout,
                    document.graph,
                    document.layout,
                    std::move(acceptedCheckpoint)};
        }

        // The payload joins the existing source codecs with the accepted layout fingerprint.
        Result<std::vector<std::byte>> EncodeDecisionRecovery(const DecisionRecoveryCapture &capture) {
            const auto &layoutBase = capture.acceptedLayout;
            using Encoded = Result<std::vector<std::byte>>;
            const auto graph = AI::DecisionPlanCodec::EncodeSource(std::span{capture.graph.get(), 1}, capture.graph->asset);
            if (graph.HasError())
                return Encoded::Failure(graph.ErrorValue());
            const auto layout = EncodeDecisionLayout(*capture.layout, capture.asset, capture.graph->asset);
            if (layout.HasError())
                return Encoded::Failure(layout.ErrorValue());
            const auto graphBytes = std::as_bytes(std::span{graph.Value()});
            const auto fingerprint = std::as_bytes(std::span{layoutBase.digest.bytes});
            const auto headerSize = LegacyDigestOffset + LayoutSizeBytes + fingerprint.size() + PayloadLengthBytes;
            if (graphBytes.size() + layout.Value().size() > RecoveryLimits.maximumRecordBytes - headerSize)
                return Encoded::Failure(MakeError(Assets::AssetSourceErrors::Limit));
            std::vector<std::byte> payload;
            payload.reserve(headerSize + graphBytes.size() + layout.Value().size());
            payload.push_back(RecoveryVersion);
            payload.push_back(layoutBase.exists ? std::byte{1} : std::byte{0});
            AppendRecoveryInteger(payload, layoutBase.bytes, LayoutSizeBytes);
            payload.insert(payload.end(), fingerprint.begin(), fingerprint.end());
            AppendRecoveryInteger(payload, graphBytes.size(), PayloadLengthBytes);
            payload.insert(payload.end(), graphBytes.begin(), graphBytes.end());
            payload.insert(payload.end(), layout.Value().begin(), layout.Value().end());
            return Encoded::Success(std::move(payload));
        }

        Result<void> PublishDecisionRecoveryCheckpoint(const DecisionRecoveryCapture &capture, DocumentRecoveryService &recovery,
                                                       const CancellationToken &cancellation = {}) {
            using Written = Result<void>;
            try {
                if (cancellation.IsCancellationRequested())
                    return JobCancelled();
                auto payload = EncodeDecisionRecovery(capture);
                if (payload.HasError())
                    return Written::Failure(std::move(payload).ErrorValue());
                const auto now =
                    std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
                const DocumentRecoveryRecord record{.asset = capture.asset,
                                                    .document = capture.document.key,
                                                    .sessionOwner = capture.session,
                                                    .sessionGeneration = capture.document.instance.Value(),
                                                    .revision = capture.revision,
                                                    .capturedAtUnixSeconds = static_cast<std::uint64_t>(now),
                                                    .acceptedSource = capture.acceptedSource,
                                                    .state = ComputeSha256(payload.Value()),
                                                    .payload = std::move(payload).Value()};
                return capture.acceptedCheckpoint ? recovery.ReplaceAccepted(record, *capture.acceptedCheckpoint, cancellation)
                                                  : recovery.Write(record, cancellation);
            } catch (const std::bad_alloc &) {
                return Written::Failure(MakeError(Assets::AssetSourceErrors::Limit));
            }
        }

        struct DecisionRecoverySections final {
            std::span<const std::byte> graph;
            std::span<const std::byte> layout;
        };

        /** @brief Accepts both version-one encodings without relaxing the exact layout identity fence. */
        Result<DecisionRecoverySections> SplitDecisionRecovery(const std::span<const std::byte> bytes,
                                                               const Assets::AssetSourceIdentity &layoutBase) {
            using Sections = Result<DecisionRecoverySections>;
            const auto fingerprint = std::as_bytes(std::span{layoutBase.digest.bytes});
            const auto legacyLengthOffset = LegacyDigestOffset + fingerprint.size();
            if (bytes.size() <= legacyLengthOffset + PayloadLengthBytes || bytes.front() != RecoveryVersion)
                return Sections::Failure(MakeError(Application::DecisionCookErrors::Invalid));
            if (bytes[1] != (layoutBase.exists ? std::byte{1} : std::byte{0}))
                return Sections::Failure(MakeError(Assets::AssetSourceErrors::Conflict));

            const auto canonicalLengthOffset = legacyLengthOffset + LayoutSizeBytes;
            const bool graphFirst =
                bytes.size() > canonicalLengthOffset + PayloadLengthBytes &&
                ReadRecoveryInteger(bytes.subspan(LegacyDigestOffset, LayoutSizeBytes)) == layoutBase.bytes &&
                std::ranges::equal(bytes.subspan(LegacyDigestOffset + LayoutSizeBytes, fingerprint.size()), fingerprint);
            if (!graphFirst && !std::ranges::equal(bytes.subspan(LegacyDigestOffset, fingerprint.size()), fingerprint))
                return Sections::Failure(MakeError(Assets::AssetSourceErrors::Conflict));

            const auto lengthOffset = graphFirst ? canonicalLengthOffset : legacyLengthOffset;
            const auto firstSize = static_cast<std::size_t>(ReadRecoveryInteger(bytes.subspan(lengthOffset, PayloadLengthBytes)));
            const auto data = bytes.subspan(lengthOffset + PayloadLengthBytes);
            if (firstSize == 0 || firstSize >= data.size())
                return Sections::Failure(MakeError(Application::DecisionCookErrors::Invalid));
            const auto first = data.first(firstSize);
            const auto second = data.subspan(firstSize);
            const DecisionRecoverySections sections =
                graphFirst ? DecisionRecoverySections{first, second} : DecisionRecoverySections{second, first};
            if (sections.graph.size() > AI::DecisionCodecLimits{}.maximumBytes || sections.layout.size() > MaximumDecisionLayoutBytes)
                return Sections::Failure(MakeError(Application::DecisionCookErrors::Invalid));
            return Sections::Success(sections);
        }

        Result<DecisionGraphDocumentRoot> DecodeDecisionRecovery(const DecisionGraphWorkspaceDocument &document,
                                                                 const DocumentRecoveryRecord &record,
                                                                 const Assets::AssetSourceIdentity &layoutBase) {
            using Decoded = Result<DecisionGraphDocumentRoot>;
            const std::span<const std::byte> bytes{record.payload};
            if (ComputeSha256(bytes) != record.state)
                return Decoded::Failure(MakeError(Application::DecisionCookErrors::Invalid));
            const auto sections = SplitDecisionRecovery(bytes, layoutBase);
            if (sections.HasError())
                return Decoded::Failure(sections.ErrorValue());
            auto layout = DecodeDecisionLayout(sections.Value().layout, document.asset, document.graph->asset);
            if (layout.HasError())
                return Decoded::Failure(std::move(layout).ErrorValue());
            const auto graph = sections.Value().graph;
            AI::DecisionGraphAssetId root;
            auto sources = AI::DecisionPlanCodec::DecodeSource({std::bit_cast<const std::uint8_t *>(graph.data()), graph.size()}, root);
            if (sources.HasError())
                return Decoded::Failure(std::move(sources).ErrorValue());
            if (root != document.graph->asset || sources.Value().size() != 1 || sources.Value().front().asset != root ||
                sources.Value().front().body.index() != document.graph->body.index())
                return Decoded::Failure(MakeError(Application::DecisionCookErrors::Invalid));
            return Decoded::Success({std::make_shared<const AI::DecisionGraphSource>(std::move(sources.Value().front())),
                                     std::make_shared<const DecisionGraphLayout>(std::move(layout).Value()), ComputeSha256(graph)});
        }

        Result<void> CheckDecisionRecoveryBase(const std::filesystem::path &root, const Assets::AssetRegistrySnapshot &registry,
                                               const DecisionGraphWorkspaceDocument &document,
                                               const Assets::AssetSourceIdentity &layoutBase) {
            using Checked = Result<void>;
            const auto *registered = registry.Find(document.asset);
            if (!registered || registered->sourcePath.String() != document.identity.key.source.Value())
                return Checked::Failure(MakeError(Assets::AssetSourceErrors::Conflict));
            const auto maximum = AI::DecisionCodecLimits{}.maximumBytes;
            const auto graph =
                Assets::AssetCookInputSnapshot::CaptureSelected(root, registry, std::span{&document.asset, 1},
                                                                {.maximumSourceBytes = maximum, .maximumAssets = 1}, maximum);
            if (graph.HasError())
                return Checked::Failure(graph.ErrorValue());
            const auto &source = graph.Value().Sources().front();
            const Assets::AssetSourceIdentity sourceIdentity{true, source.bytes.size(), source.sourceDigest};
            const auto path = Foundation::Paths::Resolve(root, source.record.sourcePath);
            const auto layout = Assets::CaptureAssetSource(root, DecisionLayoutPath(path), MaximumDecisionLayoutBytes);
            if (layout.HasError())
                return Checked::Failure(layout.ErrorValue());
            if (sourceIdentity != document.recovery->acceptedSource || layout.Value().identity != layoutBase)
                return Checked::Failure(MakeError(Assets::AssetSourceErrors::Conflict));
            return graph.Value().VerifyUnchanged();
        }

        bool OwnsDecisionRecovery(const DocumentRecoveryRecord &record, Assets::AssetId session, DocumentInstanceId instance) {
            return record.sessionOwner == session && record.sessionGeneration == instance.Value();
        }
    }  // namespace

    void EditorWorkspaceController::ObserveAiDocumentRecovery() {
        if (!m_aiDocumentRecovery)
            return;
        const auto terminal = m_aiDocumentRecovery->job.Snapshot();
        if (!terminal || !terminal->terminalResult)
            return;
        auto work = std::move(*m_aiDocumentRecovery);
        m_aiDocumentRecovery.reset();
        if (terminal->state != JobState::Succeeded) {
            if (terminal->state != JobState::Cancelled && terminal->terminalResult->error)
                LOG_ERROR("editor.ai_recovery", "AI recovery checkpoint failed: %s", terminal->terminalResult->error->message.c_str());
            return;
        }
        const auto acknowledge = [&](auto &draft) {
            draft.recoveryRevision = std::max(draft.recoveryRevision, work.revision);
            if (draft.acceptedRecovery == work.acceptedCheckpoint)
                draft.acceptedRecovery.reset();
        };
        auto &drafts = m_decisionAuthoring->drafts;
        if (const auto draft = drafts.find(work.instance); draft != drafts.end()) {
            acknowledge(draft->second);
            return;
        }
        if (AcknowledgeEnvironmentQueryRecovery(work.instance, work.revision, work.acceptedCheckpoint))
            return;
        if (const auto blackboard = m_blackboardAuthoring->recovery.find(work.instance);
            blackboard != m_blackboardAuthoring->recovery.end())
            acknowledge(blackboard->second);
    }

    void EditorWorkspaceController::JoinAiDocumentRecovery(const std::optional<DocumentInstanceId> instance) {
        if (!m_aiDocumentRecovery || (instance && m_aiDocumentRecovery->instance != *instance))
            return;
        static_cast<void>(m_aiDocumentRecovery->job.Wait());
        ObserveAiDocumentRecovery();
    }

    void EditorWorkspaceController::UpdateAiDocumentRecovery(const float elapsedSeconds, const int intervalMinutes) {
        ObserveAiDocumentRecovery();
        if (m_aiAutosaveDiscarded || !m_mutations || !m_durableFiles || !m_workspaceSession.IsValid() || intervalMinutes <= 0 ||
            !std::isfinite(elapsedSeconds) || elapsedSeconds <= 0)
            return;
        m_aiRecoverySeconds += elapsedSeconds;
        const bool due = m_aiRecoverySeconds >= static_cast<float>(intervalMinutes) * 60.0F;
        if (!m_sourceRecoveryJobs) {
            if (due)
                FlushAiDocumentRecovery();
            return;
        }
        if (due && m_aiRecoveryQueue.empty()) {
            m_aiRecoverySeconds = 0;
            for (const auto &document : m_viewModel->Ai().decisionGraphDocuments)
                if (document.dirty)
                    m_aiRecoveryQueue.push_back(document.identity.instance);
            for (const auto &document : m_viewModel->Ai().environmentQueryDocuments)
                if (document.dirty)
                    m_aiRecoveryQueue.push_back(document.identity.instance);
            for (const auto &document : m_viewModel->Ai().blackboardDocuments)
                if (document.snapshot.dirty)
                    m_aiRecoveryQueue.push_back(document.snapshot.document.instance);
        }
        if (!m_aiDocumentRecovery && !m_aiRecoveryQueue.empty())
            StartQueuedAiDocumentRecovery();
    }

    void EditorWorkspaceController::StartQueuedAiDocumentRecovery() {
        const auto instance = m_aiRecoveryQueue.back();
        m_aiRecoveryQueue.pop_back();
        if (m_blackboardAuthoring->recovery.contains(instance)) {
            CheckpointBlackboard(instance, false);
            return;
        }
        if (TryStartEnvironmentQueryRecovery(instance))
            return;
        const auto &documents = m_viewModel->Ai().decisionGraphDocuments;
        const auto document = std::ranges::find_if(documents, [instance](const auto &entry) {
            return entry.identity.instance == instance;
        });
        auto &drafts = m_decisionAuthoring->drafts;
        const auto draft = drafts.find(instance);
        if (document == documents.end() || !document->dirty || document->recovery || draft == drafts.end() ||
            draft->second.recoveryRevision >= document->revision || HasPendingBlackboardReferenceEdit(instance))
            return;
        const auto capture = CaptureDecisionRecovery(*document, m_workspaceSession, draft->second.acceptedBytes,
                                                     draft->second.acceptedLayout, draft->second.acceptedRecovery);
        auto submitted = m_sourceRecoveryJobs->SubmitResult({.priority = JobPriority::Background, .resource = JobResource::Io},
                                                            [root = ProjectRoot(), mutations = m_mutations, files = m_durableFiles,
                                                             capture](const CancellationToken &cancellation) {
            DocumentRecoveryService recovery(root, *mutations, *files, RecoveryLimits);
            return PublishDecisionRecoveryCheckpoint(capture, recovery, cancellation);
        });
        if (submitted.HasError()) {
            LOG_ERROR("editor.decision_recovery", "Decision recovery scheduling failed: %s", submitted.ErrorValue().message.c_str());
            return;
        }
        draft->second.recoveryAttempted = true;
        m_aiDocumentRecovery.emplace(
            AiDocumentRecoveryWork{instance, capture.revision, std::move(submitted).Value(), capture.acceptedCheckpoint});
    }

    void EditorWorkspaceController::FlushAiDocumentRecovery() {
        JoinAiDocumentRecovery();
        m_aiRecoveryQueue.clear();
        m_aiRecoverySeconds = 0;
        if (m_aiAutosaveDiscarded || !m_mutations || !m_durableFiles || !m_workspaceSession.IsValid())
            return;
        auto &drafts = m_decisionAuthoring->drafts;
        for (auto &document : m_viewModel->Ai().decisionGraphDocuments) {
            const auto draft = drafts.find(document.identity.instance);
            if (draft == drafts.end() || HasPendingBlackboardReferenceEdit(document.identity.instance))
                continue;
            const auto result =
                document.dirty ? WriteDecisionRecovery(document, draft->second) : DiscardOwnedDecisionRecovery(document, draft->second);
            if (result.HasError())
                LOG_ERROR("editor.decision_recovery", "Decision recovery checkpoint failed: %s", result.ErrorValue().message.c_str());
        }
        FlushEnvironmentQueryRecovery();
        FlushBlackboardRecovery();
    }

    Result<void> EditorWorkspaceController::DiscardAiDocumentAutosaves() {
        JoinAiDocumentRecovery();
        auto &drafts = m_decisionAuthoring->drafts;
        for (const auto &document : m_viewModel->Ai().decisionGraphDocuments) {
            const auto draft = drafts.find(document.identity.instance);
            if (draft != drafts.end()) {
                if (auto cleared = DiscardOwnedDecisionRecovery(document, draft->second); cleared.HasError())
                    return cleared;
            }
        }
        if (auto cleared = DiscardEnvironmentQueryAutosaves(); cleared.HasError())
            return cleared;
        for (const auto &document : m_viewModel->Ai().blackboardDocuments) {
            if (const auto cleared = ClearBlackboardRecovery(document.snapshot); cleared.HasError())
                return cleared;
        }
        m_aiRecoveryQueue.clear();
        m_aiAutosaveDiscarded = true;
        return Result<void>::Success();
    }

    Result<void> EditorWorkspaceController::WriteDecisionRecovery(const DecisionGraphWorkspaceDocument &document,
                                                                  DecisionGraphDraft &draft) {
        if (document.recovery || draft.recoveryRevision >= document.revision)
            return Result<void>::Success();
        const auto capture =
            CaptureDecisionRecovery(document, m_workspaceSession, draft.acceptedBytes, draft.acceptedLayout, draft.acceptedRecovery);
        DocumentRecoveryService recovery(ProjectRoot(), *m_mutations, *m_durableFiles, RecoveryLimits);
        draft.recoveryAttempted = true;
        auto result = PublishDecisionRecoveryCheckpoint(capture, recovery);
        if (result.HasValue()) {
            draft.recoveryRevision = document.revision;
            draft.acceptedRecovery.reset();
        }
        return result;
    }

    void EditorWorkspaceController::InspectDecisionRecovery(DecisionGraphWorkspaceDocument &document) {
        if (!document.editable || !m_mutations || !m_durableFiles || !m_workspaceSession.IsValid())
            return;
        const DocumentRecoveryService recovery(ProjectRoot(), *m_mutations, *m_durableFiles, RecoveryLimits);
        auto existing = recovery.Inspect(document.asset, document.identity.key);
        if (existing.HasError()) {
            LOG_ERROR("editor.decision_recovery", "Decision recovery read failed: %s", existing.ErrorValue().message.c_str());
            return;
        }
        if (!existing.Value() || OwnsDecisionRecovery(*existing.Value(), m_workspaceSession, document.identity.instance))
            document.recovery.reset();
        else if (!document.recovery || *document.recovery != *existing.Value())
            document.recovery = std::make_shared<const DocumentRecoveryRecord>(std::move(*existing.Value()));
    }

    /** @copydoc EditorWorkspaceController::ProcessDecisionRecovery */
    void EditorWorkspaceController::ProcessDecisionRecovery(DecisionGraphDocumentFence fence,
                                                            const std::shared_ptr<const DocumentRecoveryRecord> &record,
                                                            DecisionRecoveryAction action) {
        if (!m_mutations || !m_durableFiles)
            return;
        if (m_viewModel->ActiveDocument() != fence.instance)
            return;
        auto &documents = m_viewModel->Ai().decisionGraphDocuments;
        const auto document = std::ranges::find_if(documents, [fence](const auto &entry) {
            return entry.identity.instance == fence.instance && entry.revision == fence.revision;
        });
        if (document == documents.end() || document->recovery != record)
            return;
        try {
            JoinAiDocumentRecovery(fence.instance);
            auto &drafts = m_decisionAuthoring->drafts;
            const auto draft = drafts.find(fence.instance);
            DocumentRecoveryService recovery(ProjectRoot(), *m_mutations, *m_durableFiles, RecoveryLimits);
            const auto result = [&]() -> Result<void> {
                if (action == DecisionRecoveryAction::Discard)
                    return recovery.Discard(*document->recovery);
                if (draft == drafts.end() || HasPendingBlackboardReferenceEdit(fence.instance))
                    return Result<void>::Failure(MakeError(Application::DecisionCookErrors::Stale));
                return RestoreDecisionRecovery(*document, draft->second);
            }();
            if (result.HasValue()) {
                document->recovery.reset();
                document->diagnostic.reset();
            } else {
                document->diagnostic = result.ErrorValue();
                PublishDecisionGraphDiagnostics(*document->diagnostic);
            }
        } catch (const std::bad_alloc &) {
            document->diagnostic = MakeError(Assets::AssetSourceErrors::Limit);
        }
    }

    Result<void> EditorWorkspaceController::RestoreDecisionRecovery(DecisionGraphWorkspaceDocument &document, DecisionGraphDraft &draft) {
        using Restored = Result<void>;
        const auto &record = *document.recovery;
        if (document.dirty || document.conflict ||
            record.acceptedSource != Assets::AssetSourceIdentity{true, draft.acceptedBytes, document.source})
            return Restored::Failure(MakeError(Assets::AssetSourceErrors::Conflict));
        const auto root = ProjectRoot();
        DocumentRecoveryService recovery(root, *m_mutations, *m_durableFiles, RecoveryLimits);
        const auto current = recovery.Inspect(document.asset, document.identity.key);
        if (current.HasError())
            return Restored::Failure(current.ErrorValue());
        if (!current.Value() || *current.Value() != record)
            return Restored::Failure(MakeError(Application::DecisionCookErrors::Stale));
        auto decoded = DecodeDecisionRecovery(document, record, draft.acceptedLayout);
        if (decoded.HasError())
            return Restored::Failure(std::move(decoded).ErrorValue());
        const auto &candidate = decoded.Value();
        if (auto validated = ValidateDecisionDraftRoot(*candidate.graph, document); validated.HasError())
            return validated;
        const auto canvas = ProjectDecisionCanvas(*candidate.graph, {document.identity.instance, document.revision}, document.editable);
        if (PruneDecisionLayout(*candidate.layout, canvas) != *candidate.layout ||
            (!document.layoutWritable && *candidate.layout != *document.layout))
            return Restored::Failure(MakeError(Application::DecisionCookErrors::Invalid));
        const auto registry = m_mutableAssetRegistry ? m_mutableAssetRegistry->Snapshot() : m_assetRegistry;
        if (auto checked = CheckDecisionRecoveryBase(root, registry, document, draft.acceptedLayout); checked.HasError())
            return checked;
        if (draft.currentDigest == candidate.digest && *document.layout == *candidate.layout)
            return recovery.Discard(record);
        auto prepared = draft.history.PrepareChange(CaptureDecisionHistoryFence(document, draft), std::move(decoded).Value(),
                                                    draft.acceptedBytes + record.payload.size());
        if (prepared.HasError())
            return Restored::Failure(std::move(prepared).ErrorValue());
        auto reservation = std::move(prepared).Value();
        if (!PublishDecisionGraphChange(document, draft, reservation))
            return Restored::Failure(MakeError(Application::DecisionCookErrors::Stale));
        draft.acceptedRecovery = document.recovery;
        ProjectDecisionGraphDraft(document, draft);
        return Restored::Success();
    }

    Result<void> EditorWorkspaceController::DiscardOwnedDecisionRecovery(const DecisionGraphWorkspaceDocument &document,
                                                                         DecisionGraphDraft &draft) {
        using Discarded = Result<void>;
        JoinAiDocumentRecovery(document.identity.instance);
        if (!draft.recoveryAttempted && !draft.acceptedRecovery)
            return Discarded::Success();
        DocumentRecoveryService recovery(ProjectRoot(), *m_mutations, *m_durableFiles, RecoveryLimits);
        const auto existing = recovery.Inspect(document.asset, document.identity.key);
        if (existing.HasError())
            return Discarded::Failure(existing.ErrorValue());
        if (existing.Value()) {
            const auto &record = *existing.Value();
            if (OwnsDecisionRecovery(record, m_workspaceSession, document.identity.instance) ||
                (draft.acceptedRecovery && record == *draft.acceptedRecovery)) {
                if (const auto discarded = recovery.Discard(record); discarded.HasError())
                    return discarded;
            }
        }
        draft.recoveryAttempted = false;
        draft.recoveryRevision = 0;
        draft.acceptedRecovery.reset();
        return Discarded::Success();
    }

    void EditorWorkspaceController::DiscardDecisionRecoveryAfterSave(DecisionGraphWorkspaceDocument &document, DecisionGraphDraft &draft) {
        if (const auto discarded = DiscardOwnedDecisionRecovery(document, draft); discarded.HasError())
            LOG_ERROR("editor.decision_recovery", "Saved Decision recovery cleanup failed: %s", discarded.ErrorValue().message.c_str());
    }
}  // namespace Horo::Editor
