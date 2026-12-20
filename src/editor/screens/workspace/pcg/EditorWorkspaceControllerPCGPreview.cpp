#include "Horo/Editor/PCGPreviewSession.h"
#include "PCGWorkspace.h"
#include "PCGWorkspaceState.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Check all replacement inputs before retiring any live previews. */
        [[nodiscard]] bool ValidPreviewInputs(const PCGPreviewInputs &inputs) noexcept {
            return inputs.spatial.IsValid() && inputs.schema && inputs.maximumPointsPerOutput > 0 &&
                   inputs.maximumPointsPerOutput <= 65'536 && inputs.evaluation.providerContent != Sha256Digest{};
        }
    }  // namespace

    PCGWorkspaceState::Preview::Preview(const DocumentInstanceId document, std::unique_ptr<PCGPreviewSession> session) noexcept
        : document(document), session(std::move(session)) {}

    PCGWorkspaceState::Preview::~Preview() = default;
    PCGWorkspaceState::Preview::Preview(Preview &&) noexcept = default;
    PCGWorkspaceState::Preview &PCGWorkspaceState::Preview::operator=(Preview &&) noexcept = default;

    /** @copydoc EditorWorkspaceController::HasPCGPreviewGrant */
    bool EditorWorkspaceController::HasPCGPreviewGrant() const noexcept {
        const auto &catalog = PCGWorkspaceCatalog(m_viewModel->pcgCatalog.get()).schemas;
        return catalog.IsValid() && catalog.Capabilities().granted.Contains(PCG::PCGCapability::EditorPreview);
    }

    /** @copydoc EditorWorkspaceController::RequestPCGPreview */
    Result<void> EditorWorkspaceController::RequestPCGPreview(DocumentInstanceId instance, CancellationToken cancellation) {
        if (m_pcg->shutdown || !m_pcg->jobs || !m_pcg->previewInputs)
            return Result<void>::Failure(MakeError(PCGDocumentError(PCGDocumentCommandFailureReason::Closed)));
        if (!HasPCGPreviewGrant())
            return Result<void>::Failure(MakeError(PCGDocumentError(PCGDocumentCommandFailureReason::Unauthorized)));
        auto document = m_pcg->documents.Snapshot(instance);
        if (document.HasError())
            return Result<void>::Failure(document.ErrorValue());
        auto &previews = m_pcg->previews;
        auto found = std::ranges::find(previews, instance, &PCGWorkspaceState::Preview::document);
        if (found == previews.end()) {
            if (previews.size() >= 8 || m_pcg->nextPreviewWorld == std::numeric_limits<std::uint64_t>::max())
                return Result<void>::Failure(MakeError(PCGDocumentError(PCGDocumentCommandFailureReason::Limit)));
            auto session = std::make_unique<PCGPreviewSession>(*m_pcg->jobs, PCG::PCGWorldId::Create(m_pcg->nextPreviewWorld).Value());
            previews.emplace_back(instance, std::move(session));
            ++m_pcg->nextPreviewWorld;
            found = std::prev(previews.end());
        }
        const auto &inputs = *m_pcg->previewInputs;
        if (auto submitted = found->session->Request({document.Value(),
                                                      PCGWorkspaceCatalog(m_viewModel->pcgCatalog.get()).schemas,
                                                      inputs.spatial,
                                                      inputs.schema,
                                                      {},
                                                      inputs.evaluation,
                                                      inputs.maximumPointsPerOutput,
                                                      cancellation});
            submitted.HasError())
            return Result<void>::Failure(submitted.ErrorValue());
        UpdatePCGPreviews();
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::CancelPCGPreview */
    void EditorWorkspaceController::CancelPCGPreview(const DocumentInstanceId instance) {
        const auto owner = std::ranges::find(m_pcg->previews, instance, &PCGWorkspaceState::Preview::document);
        if (owner != m_pcg->previews.end())
            static_cast<void>(owner->session->Cancel());
        UpdatePCGPreviews();
    }

    /** @copydoc EditorWorkspaceController::UpdatePCGPreviews */
    void EditorWorkspaceController::UpdatePCGPreviews() {
        const auto *spatial = m_pcg->previewInputs ? &m_pcg->previewInputs->spatial : nullptr;
        for (auto &owner : m_pcg->previews) {
            const auto document = m_pcg->documents.Snapshot(owner.document);
            auto current = owner.session->Advance(document.HasValue() ? &document.Value() : nullptr, spatial);
            const auto projection = std::ranges::find(m_viewModel->pcgDocuments, owner.document, [](const auto &entry) {
                return entry.snapshot.identity.instance;
            });
            if (projection != m_viewModel->pcgDocuments.end() && current.HasValue()) {
                projection->preview = std::move(current).Value();
                if (spatial)
                    projection->previewRegion = spatial->Bounds();
            }
        }
    }

    /** @copydoc EditorWorkspaceController::ReplacePCGPreviewInputs */
    Result<void> EditorWorkspaceController::ReplacePCGPreviewInputs(PCGPreviewInputs inputs) {
        if (m_pcg->shutdown)
            return Result<void>::Failure(MakeError(PCGDocumentError(PCGDocumentCommandFailureReason::Closed)));
        // Document query also enforces the workspace/document owner lane before touching preview state.
        if (const auto documents = m_pcg->documents.Snapshots(); documents.HasError())
            return Result<void>::Failure(documents.ErrorValue());
        if (!ValidPreviewInputs(inputs))
            return Result<void>::Failure(MakeError(PCGDocumentError(PCGDocumentCommandFailureReason::Invalid)));
        for (auto &owner : m_pcg->previews)
            static_cast<void>(owner.session->Cancel());
        m_pcg->previewInputs = std::move(inputs);
        for (auto &projection : m_viewModel->pcgDocuments)
            projection.previewAvailable = m_pcg->jobs && HasPCGPreviewGrant();
        UpdatePCGPreviews();
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::RetirePCGPreview */
    void EditorWorkspaceController::RetirePCGPreview(DocumentInstanceId instance) {
        // Explicit document close only. Session destruction cancels/joins; panel focus/hide does not release jobs.
        std::erase_if(m_pcg->previews, [instance](const auto &owner) {
            return owner.document == instance;
        });
    }
}  // namespace Horo::Editor
