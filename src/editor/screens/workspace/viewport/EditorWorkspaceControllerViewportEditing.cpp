#include "../commands/EditorInspectionCommandEndpoint.h"
#include "EditorPlayXrHost.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Foundation/Utf8.h"
#include "Horo/Runtime/Scene/LightComponent.h"
#include "Horo/Runtime/Scene/PrimitiveCatalog.h"
#include "Horo/Runtime/Scene/RuntimeSceneView.h"
#include "editor/core/document/SceneDocumentValidation.h"
#include "editor/core/document/ScenePersistenceValues.h"
#include "editor/core/project_model/EditorModelErrors.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/document/EditorViewportSceneExtractor.h"
#include "editor/gameplay/EditorPlaySessionController.h"
#include "editor/project_model/EditorViewportModel.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/inspection/EditorSceneCameraImpact.h"
#include "editor/screens/workspace/panels/viewport/ViewportSceneReview.h"
#include "editor/screens/workspace/scene/EditorWorkspaceSceneDocumentState.h"
#include "editor/screens/workspace/viewport/EditorWorkspaceViewportPublication.h"

#include <algorithm>
#include <array>
#include <format>
#include <limits>
#include <new>
#include <numeric>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace Horo::Editor {
    namespace {
        /** @brief Owner review uses the same bounded object scope as viewport inspection. */
        constexpr auto MaximumProposalObjects = ObjectInspectionRequest::MaximumObjects;
        static_assert(MaximumProposalObjects == SceneApprovalRecoveryReceipt::MaximumAffectedObjects);

        /** @brief Reuse the authored Scene rejection vocabulary for viewport admission. */
        Error RejectReview(SceneTransactionFailure failure) {
            return MakeError(SceneTransactionError(failure));
        }

        /** @brief Keeps the callback alive during reentrant retirement and denies nested checks. */
        struct AgentSceneAuthorityCheck final {
            std::function<bool()> authorize;
            bool checking{};

            bool Run() noexcept {
                if (std::exchange(checking, true))
                    return false;
                bool allowed = false;
                try {
                    allowed = authorize();
                } catch (...) {
                    // A failed authority check cannot approve a scene change.
                }
                checking = false;
                return allowed;
            }
        };

        /** @brief Detached view data and position changes consumed by the existing viewport preview. */
        struct AgentSceneReviewProjection final {
            EditorWorkspaceViewModel::AgentSceneReviewView view;
            std::vector<SceneObjectTransformPreview> transforms;
            std::vector<SceneReviewPrimitiveGhost> creations;
        };

        /** @brief Selects the additional review step for authored transforms and camera changes. */
        bool RequiresSpatialConfirmation(const SceneReplacementImpact &impact) {
            return impact.createdObjects != 0 || impact.changesWorldTransforms || impact.changesCameras;
        }

        /** @brief Destructive and spatial changes require a separate local impact confirmation. */
        bool RequiresImpactConfirmation(const SceneReplacementImpact &impact) {
            return impact.removedObjects != 0 || RequiresSpatialConfirmation(impact);
        }

        /** @brief The user's live viewport edits take precedence over an agent review. */
        bool HasManualScenePreview(const EditorViewportSnapshot &viewport) noexcept {
            return !viewport.transformPreviews.empty() || viewport.lightPreview.has_value();
        }

        /** @brief Projects the effective local pose and optional catalog mesh of a new root. */
        void ProjectAgentSceneCreation(const SceneObjectSnapshot &object, AgentSceneReviewProjection &projection) {
            auto &row = projection.view.creations.emplace_back(
                EditorWorkspaceViewModel::AgentSceneReviewView::Creation{object.id.value, object.name, object.localTransform, {}});
            if (object.primitiveMesh) {
                if (const auto *descriptor = Runtime::PrimitiveCatalog::Find(object.primitiveMesh->type))
                    row.primitive = descriptor->id.value;
                projection.creations.push_back({*object.primitiveMesh, object.localTransform});
            }
        }

        /** @brief Projects only effective, validated changes. */
        AgentSceneReviewProjection ProjectAgentSceneReview(const SceneDocumentTransactions::ReplacementPreview &preview,
                                                           const std::span<const SceneObjectSnapshot> objects) {
            const auto impact = preview.Impact();
            AgentSceneReviewProjection result;
            result.view.objectCount = impact.createdObjects + impact.updatedObjects + impact.removedObjects;
            result.view.requiresSpatialWarning = RequiresSpatialConfirmation(impact);
            result.view.requiresCameraWarning = impact.changesCameras;
            for (const auto &change : preview.Changes()) {
                const auto found = std::ranges::find(objects, change.object, &SceneObjectSnapshot::id);
                if (found == objects.end()) {
                    ProjectAgentSceneCreation(*change.desired, result);
                    continue;
                }
                const auto &prior = *found;
                if (!change.desired) {
                    result.view.removals.push_back({prior.id.value, prior.name});
                    continue;
                }
                if (prior.localTransform != change.desired->localTransform) {
                    result.transforms.push_back({change.object, change.desired->localTransform});
                    result.view.transforms.push_back({prior.id.value, prior.name, prior.localTransform, change.desired->localTransform});
                }
                if (prior.name != change.desired->name)
                    result.view.renames.push_back({prior.id.value, prior.name, change.desired->name});
                if (prior.components.light != change.desired->components.light)
                    result.view.lights.push_back({prior.id.value, prior.name, change.desired->components.light->enabled});
            }
            return result;
        }

        /** @brief Applies the same name rules to construction and rename proposals. */
        bool ValidAgentObjectName(const std::string_view name) {
            return IsValidSceneObjectName(name) && IsValidUtf8ScalarSequence(name) &&
                   std::ranges::none_of(name, [](const unsigned char byte) { return byte < 0x20 || byte == 0x7f; });
        }
    }  // namespace

    /** @copydoc EditorWorkspaceController::CanReviewAgentSceneEdits */
    bool EditorWorkspaceController::CanReviewAgentSceneEdits() const {
        const auto active = ReadAuthoredRuntimeScene();
        return InspectSceneRevision().HasValue() && active && HasCurrentInspectionGeometry(*active) && !m_cameraPreview &&
               !m_activeTerrainDocument && !m_viewModel->recoveryAvailable && !m_playSession->IsActive() && !m_assetPlacementPreviewActive &&
               !HasPrefabDrop();
    }

    /** @copydoc EditorWorkspaceController::FindAgentSceneEditTarget */
    Result<const SceneObjectSnapshot *> EditorWorkspaceController::FindAgentSceneEditTarget(const SceneObjectId id) const {
        using Output = Result<const SceneObjectSnapshot *>;
        const auto &objects = SceneState().document.Objects();
        const auto object = std::ranges::find(objects, id, &SceneObjectSnapshot::id);
        const auto visible = std::ranges::find(m_viewModel->objects, id, &SceneObject::id);
        if (object == objects.end() || object->generated || visible == m_viewModel->objects.end() || !visible->effectivelyVisible)
            return Output::Failure(RejectReview(SceneTransactionFailure::Invalid));
        if (visible->effectivelyLocked)
            return Output::Failure(MakeError(SceneDocumentErrors::ObjectLocked));
        return Output::Success(std::to_address(object));
    }

    /** @copydoc EditorWorkspaceController::InspectAgentSceneEditTargets */
    Result<void> EditorWorkspaceController::InspectAgentSceneEditTargets(const InspectionSceneRevision revision,
                                                                         const std::span<const std::uint64_t> objects) const {
        if (objects.size() > MaximumProposalObjects)
            return Result<void>::Failure(RejectReview(SceneTransactionFailure::Invalid));
        const auto current = InspectSceneRevision();
        if (current.HasError() || current.Value() != revision)
            return Result<void>::Failure(RejectReview(SceneTransactionFailure::Stale));
        for (const auto id : objects) {
            const auto target = FindAgentSceneEditTarget({id});
            if (target.HasError())
                return Result<void>::Failure(target.ErrorValue());
        }
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::CaptureAgentSceneReplacement */
    Result<SceneObjectReplacement> EditorWorkspaceController::CaptureAgentSceneReplacement(const SceneObjectId id) const {
        using Output = Result<SceneObjectReplacement>;
        const auto target = FindAgentSceneEditTarget(id);
        if (target.HasError())
            return Output::Failure(target.ErrorValue());
        const auto &object = *target.Value();
        const auto fingerprint = FingerprintSceneObjectContent(object, MaximumSceneObjectFingerprintBytes);
        if (fingerprint.HasError())
            return Output::Failure(fingerprint.ErrorValue());
        return Output::Success({.object = id, .priorContent = fingerprint.Value(), .desired = object});
    }

    /** @copydoc EditorWorkspaceController::FindOrCaptureAgentSceneReplacement */
    Result<SceneObjectReplacement *> EditorWorkspaceController::FindOrCaptureAgentSceneReplacement(
        const SceneObjectId id, std::vector<SceneObjectReplacement> &changes) const {
        using Output = Result<SceneObjectReplacement *>;
        const auto found = std::ranges::find(changes, id, &SceneObjectReplacement::object);
        if (found != changes.end())
            return Output::Success(std::to_address(found));
        auto captured = CaptureAgentSceneReplacement(id);
        if (captured.HasError())
            return Output::Failure(captured.ErrorValue());
        return Output::Success(&changes.emplace_back(std::move(captured).Value()));
    }

    /** @copydoc EditorWorkspaceController::StageAgentSceneLights */
    Result<void> EditorWorkspaceController::StageAgentSceneLights(const std::span<const AgentSceneLightUpdate> lights,
                                                                  std::vector<SceneObjectReplacement> &changes) const {
        for (const auto &update : lights) {
            if (std::ranges::count(lights, update.object, &AgentSceneLightUpdate::object) != 1)
                return Result<void>::Failure(RejectReview(SceneTransactionFailure::Invalid));
            const auto change = FindOrCaptureAgentSceneReplacement({update.object}, changes);
            if (change.HasError())
                return Result<void>::Failure(change.ErrorValue());
            auto &light = change.Value()->desired->components.light;
            if (!light)
                return Result<void>::Failure(RejectReview(SceneTransactionFailure::Invalid));
            light->enabled = update.enabled;
        }
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::StageAgentSceneRemovals */
    Result<void> EditorWorkspaceController::StageAgentSceneRemovals(const std::span<const AgentSceneObjectRemoval> removals,
                                                                    std::vector<SceneObjectReplacement> &changes) const {
        for (const auto &removal : removals) {
            const SceneObjectId id{removal.object};
            if (std::ranges::find(changes, id, &SceneObjectReplacement::object) != changes.end())
                return Result<void>::Failure(RejectReview(SceneTransactionFailure::Invalid));
            auto captured = CaptureAgentSceneReplacement(id);
            if (captured.HasError())
                return Result<void>::Failure(captured.ErrorValue());
            auto change = std::move(captured).Value();
            change.desired.reset();
            changes.push_back(std::move(change));
        }
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::StageAgentSceneCreations */
    Result<void> EditorWorkspaceController::StageAgentSceneCreations(const std::span<const AgentSceneObjectCreation> creations,
                                                                     std::vector<SceneObjectReplacement> &changes) const {
        auto id = SceneState().document.NextObjectId();
        if (creations.size() > std::numeric_limits<std::uint64_t>::max() - id.value)
            return Result<void>::Failure(RejectReview(SceneTransactionFailure::Capacity));
        for (const auto &creation : creations) {
            if (!ValidAgentObjectName(creation.name))
                return Result<void>::Failure(RejectReview(SceneTransactionFailure::Invalid));
            std::optional<Runtime::PrimitiveMeshDescriptor> mesh;
            if (creation.primitive) {
                const auto *descriptor = Runtime::PrimitiveCatalog::Find(*creation.primitive);
                if (!descriptor || !descriptor->isRenderable || !descriptor->meshType ||
                    descriptor->creationGroup == Runtime::PrimitiveCreationGroup::NotCreatable)
                    return Result<void>::Failure(MakeError(SceneDocumentErrors::PrimitiveNotCreatable));
                mesh = Runtime::PrimitiveMeshDescriptor::Defaults(*descriptor->meshType);
            }
            changes.push_back({.object = id, .desired = SceneObjectSnapshot{.id = id, .name = creation.name,
                                                                           .localTransform = creation.transform, .primitiveMesh = mesh}});
            ++id.value;
        }
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::StageAgentSceneUpdates */
    Result<void> EditorWorkspaceController::StageAgentSceneUpdates(const std::span<const SceneObjectTransformUpdate> transforms,
                                                                   const std::span<const AgentSceneObjectRename> renames,
                                                                   const std::span<const AgentSceneLightUpdate> lights,
                                                                   std::vector<SceneObjectReplacement> &changes) const {
        for (const auto &update : transforms) {
            auto replacement = CaptureAgentSceneReplacement(update.object);
            if (replacement.HasError())
                return Result<void>::Failure(replacement.ErrorValue());
            auto change = std::move(replacement).Value();
            change.desired->localTransform = update.localTransform;
            changes.push_back(std::move(change));
        }
        for (const auto &rename : renames) {
            if (!ValidAgentObjectName(rename.name) || std::ranges::count(renames, rename.object, &AgentSceneObjectRename::object) != 1)
                return Result<void>::Failure(RejectReview(SceneTransactionFailure::Invalid));
            const auto replacement = FindOrCaptureAgentSceneReplacement({rename.object}, changes);
            if (replacement.HasError())
                return Result<void>::Failure(replacement.ErrorValue());
            replacement.Value()->desired->name = rename.name;
        }
        return StageAgentSceneLights(lights, changes);
    }

    /** @copydoc EditorWorkspaceController::PreviewAgentSceneEdits */
    Result<std::uint64_t> EditorWorkspaceController::PreviewAgentSceneEdits(const InspectionSceneRevision revision,
                                                                            std::span<const SceneObjectTransformUpdate> updates,
                                                                            std::span<const AgentSceneObjectRename> renames,
                                                                            CancellationToken cancellation,
                                                                            std::function<bool()> authorized,
                                                                            std::span<const AgentSceneLightUpdate> lights,
                                                                            std::span<const AgentSceneObjectRemoval> removals,
                                                                            std::span<const AgentSceneObjectCreation> creations) {
        using Output = Result<std::uint64_t>;
        if (cancellation.IsCancellationRequested())
            return Output::Failure(RejectReview(SceneTransactionFailure::Cancelled));
        const auto initialReviewSerial = m_agentSceneReviewSerial;
        ReconcileAgentSceneReview();
        const std::array counts{updates.size(), renames.size(), lights.size(), removals.size(), creations.size()};
        if (std::ranges::any_of(counts, [](const auto size) { return size > MaximumProposalObjects; }))
            return Output::Failure(RejectReview(SceneTransactionFailure::Invalid));
        const auto count = std::accumulate(counts.begin(), counts.end(), std::size_t{});
        if (count == 0 || count > MaximumProposalObjects)
            return Output::Failure(RejectReview(SceneTransactionFailure::Invalid));
        if (authorized) {
            auto check = std::make_shared<AgentSceneAuthorityCheck>(AgentSceneAuthorityCheck{std::move(authorized)});
            if (!check->Run())
                return Output::Failure(RejectReview(SceneTransactionFailure::Unauthorized));
            authorized = [check = std::move(check)] { return check->Run(); };
        }
        if (cancellation.IsCancellationRequested())
            return Output::Failure(RejectReview(SceneTransactionFailure::Cancelled));
        const auto current = InspectSceneRevision();
        if (m_agentSceneReviewSerial != initialReviewSerial || current.HasError() || current.Value() != revision ||
            m_activePrefabDocument || !CanReviewAgentSceneEdits())
            return Output::Failure(RejectReview(SceneTransactionFailure::Stale));
        // Reserve the last value for revoking the last admitted review.
        if (SceneState().agentReview || HasManualScenePreview(m_viewport.Current()) ||
            m_agentSceneReviewSerial >= std::numeric_limits<std::uint64_t>::max() - 1 ||
            revision.epoch == std::numeric_limits<std::uint64_t>::max())
            return Output::Failure(RejectReview(SceneTransactionFailure::Unauthorized));
        CancellationSource lifetime{cancellation};
        const SceneTransactionContext context{{m_workspaceSession, revision.epoch + 1},
                                              revision.revision,
                                              SceneState().document.State().value,
                                              true,
                                              lifetime.Token()};
        auto owner = SceneDocumentTransactions::Bind(SceneState().document, SceneState().history, context.session);
        if (owner.HasError())
            return Output::Failure(owner.ErrorValue());
        std::vector<SceneObjectReplacement> changes;
        changes.reserve(count);
        if (const auto staged = StageAgentSceneUpdates(updates, renames, lights, changes); staged.HasError())
            return Output::Failure(staged.ErrorValue());
        if (const auto staged = StageAgentSceneRemovals(removals, changes); staged.HasError())
            return Output::Failure(staged.ErrorValue());
        if (const auto staged = StageAgentSceneCreations(creations, changes); staged.HasError())
            return Output::Failure(staged.ErrorValue());
        auto preview = owner.Value().PreviewReplacements(context, std::move(changes), {.maximumChanges = MaximumProposalObjects});
        if (preview.HasError())
            return Output::Failure(preview.ErrorValue());
        if (preview.Value().Changes().empty())
            return Output::Failure(RejectReview(SceneTransactionFailure::Invalid));
        auto projection = ProjectAgentSceneReview(preview.Value(), SceneState().document.Objects());
        auto &view = projection.view;
        view.workspaceIdentity = m_workspaceSession.ToString();
        std::optional<Runtime::RuntimeSceneView> ghostScene;
        std::span<const EditorViewportInstance> xrDraws;
        if (!projection.transforms.empty() || !projection.creations.empty()) {
            const auto scene = ReadAuthoredRuntimeScene();
            if (!scene)
                return Output::Failure(RejectReview(SceneTransactionFailure::Stale));
            if (!view.requiresCameraWarning && !projection.transforms.empty()) {
                std::array<std::uint64_t, MaximumProposalObjects> moved;
                std::ranges::transform(projection.transforms, moved.begin(), [](const SceneObjectTransformPreview &transform) {
                    return transform.object.value;
                });
                const auto impact = ReadAgentSceneCameraImpact(*scene, std::span{moved}.first(projection.transforms.size()), {});
                view.requiresCameraWarning = impact.HasValue() && impact.Value();
            }
            const auto firstGhost = m_viewportPublication->scene.instances.size();
            const auto ghosts = StageEditorViewportSceneReviewGhosts(*scene, projection.transforms, projection.creations,
                                                                     m_viewportPublication->primitiveMeshes,
                                                                     m_viewportPublication->scene);
            if (ghosts.HasError())
                return Output::Failure(ghosts.ErrorValue());
            view.hasSpatialPreview = ghosts.Value();
            if (m_selectedXrPlayHost && view.hasSpatialPreview && projection.creations.size() == view.creations.size() &&
                view.removals.empty() && view.lights.empty() && view.renames.empty()) {
                ghostScene = scene;
                xrDraws = std::span{m_viewportPublication->scene.instances}.subspan(firstGhost);
            }
        }
        auto kind = view.renames.empty() ? DocumentChangeKind::TransformChanged : DocumentChangeKind::Renamed;
        if (!view.lights.empty())
            kind = DocumentChangeKind::ComponentChanged;
        if (!view.creations.empty())
            kind = DocumentChangeKind::Created;
        if (!view.removals.empty())
            kind = DocumentChangeKind::Deleted;
        const auto review = ++m_agentSceneReviewSerial;
        view.id = review;
        if (ghostScene && !xrDraws.empty() && xrDraws.size() <= EditorXrSceneReviewGhosts::MaximumDraws) {
            try {
                m_viewportPublication->xrReviewGhosts.emplace(ghostScene->RuntimeId(), ghostScene->DefinitionRevision(), review,
                                                              context.cancellation, xrDraws);
            } catch (const std::bad_alloc &) {
                // The normal viewport still owns the review and its text.
            }
        }
        SceneState().agentReview.emplace(review, std::move(lifetime), context, std::move(owner).Value(), std::move(preview).Value(),
                                   std::move(authorized), kind);
        auto &published = m_viewModel->EditSceneReview();
        published = std::move(view);
        if (published->hasSpatialPreview)
            AdvanceViewportSceneRevision();
        if (!IsAgentSceneReviewCurrent(review)) {
            const auto failure = context.cancellation.IsCancellationRequested() ? SceneTransactionFailure::Cancelled
                                                                                 : SceneTransactionFailure::Stale;
            static_cast<void>(CancelAgentSceneReview(review));
            return Output::Failure(RejectReview(failure));
        }
        return Output::Success(review);
    }

    /** @copydoc EditorWorkspaceController::ApproveAgentSceneReview */
    Result<void> EditorWorkspaceController::ApproveAgentSceneReview(const std::uint64_t review) {
        if (!SceneState().agentReview || SceneState().agentReview->id != review)
            return Result<void>::Failure(RejectReview(SceneTransactionFailure::Stale));
        if (!IsAgentSceneReviewCurrent(review)) {
            static_cast<void>(CancelAgentSceneReview(review));
            return Result<void>::Failure(RejectReview(SceneTransactionFailure::Stale));
        }
        if (RequiresImpactConfirmation(SceneState().agentReview->preview.Impact()) && !SceneState().agentReview->impactConfirmed)
            return Result<void>::Failure(RejectReview(SceneTransactionFailure::Unauthorized));
        auto proposal = std::move(*SceneState().agentReview);
        CancelObjectTransformPreview();
        if (proposal.context.cancellation.IsCancellationRequested())
            return Result<void>::Failure(RejectReview(SceneTransactionFailure::Cancelled));
        if (proposal.authorized && !proposal.authorized())
            return Result<void>::Failure(RejectReview(SceneTransactionFailure::Unauthorized));
        if (m_agentSceneReviewSerial != review || HasManualScenePreview(m_viewport.Current()))
            return Result<void>::Failure(RejectReview(SceneTransactionFailure::Stale));
        std::vector<SceneObjectId> affected;
        for (const auto &change : proposal.preview.Changes())
            affected.push_back(change.object);
        const bool spatialImpactConfirmed = proposal.impactConfirmed && RequiresSpatialConfirmation(proposal.preview.Impact());
        const SceneTransactionContext approval{proposal.context.session,
                                               SceneState().document.Revision().value,
                                               SceneState().document.State().value,
                                               CanReviewAgentSceneEdits(),
                                               {}};
        const auto result = proposal.owner.ApplyReviewedReplacements(approval, std::move(proposal.preview));
        if (result.HasError())
            return Result<void>::Failure(result.ErrorValue());
        if (result.Value().committed && m_defaultScenePath && m_mutations && m_durableFiles)
            m_requestedSceneRecovery = SceneApprovalRecoveryReceipt{review, {proposal.context.revision}, {result.Value().state},
                                                                   affected.size(), spatialImpactConfirmed};
        HandleDocumentCommandResult(Result<SceneCommandResult>::Success({{},
                                                                         {result.Value().revision},
                                                                         {result.Value().state},
                                                                         proposal.kind,
                                                                         std::move(affected),
                                                                         result.Value().committed}),
                                    "Apply reviewed scene edits");
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::ConfirmAgentSceneReviewImpact */
    Result<void> EditorWorkspaceController::ConfirmAgentSceneReviewImpact(const std::uint64_t review) {
        if (!IsAgentSceneReviewCurrent(review)) {
            static_cast<void>(CancelAgentSceneReview(review));
            return Result<void>::Failure(RejectReview(SceneTransactionFailure::Stale));
        }
        if (!RequiresImpactConfirmation(SceneState().agentReview->preview.Impact()))
            return Result<void>::Failure(RejectReview(SceneTransactionFailure::Invalid));
        SceneState().agentReview->impactConfirmed = true;
        m_viewModel->EditSceneReview()->impactConfirmed = true;
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::CancelAgentSceneReview */
    bool EditorWorkspaceController::CancelAgentSceneReview(const std::uint64_t review) {
        if (!SceneState().agentReview || SceneState().agentReview->id != review)
            return false;
        CancelObjectTransformPreview();
        return true;
    }

    /** @copydoc EditorWorkspaceController::ReconcileAgentSceneReview */
    void EditorWorkspaceController::ReconcileAgentSceneReview() {
        if (!SceneState().agentReview)
            return;
        const auto review = SceneState().agentReview->id;
        if (!IsAgentSceneReviewCurrent(review) && CancelAgentSceneReview(review))
            NotifyAgentSceneReviewWithdrawn();
    }

    /** @copydoc EditorWorkspaceController::IsAgentSceneReviewCurrent */
    bool EditorWorkspaceController::IsAgentSceneReviewCurrent(const std::uint64_t review) const {
        if (!SceneState().agentReview || SceneState().agentReview->id != review ||
            SceneState().agentReview->context.cancellation.IsCancellationRequested())
            return false;
        const auto authorized = SceneState().agentReview->authorized;
        if ((authorized && !authorized()) || !SceneState().agentReview || SceneState().agentReview->id != review)
            return false;
        const auto &current = *SceneState().agentReview;
        return !current.context.cancellation.IsCancellationRequested() && current.owner.CheckCurrent().HasValue() &&
               current.context.revision == SceneState().document.Revision().value &&
               CanReviewAgentSceneEdits();
    }

    /** @copydoc EditorWorkspaceController::NotifyAgentSceneReviewWithdrawn */
    void EditorWorkspaceController::NotifyAgentSceneReviewWithdrawn() {
        m_notifications.Publish("scene", NotificationSeverity::Warning,
                                Localized("workspace.viewport.agent_review.invalid", "This scene proposal is no longer current."), {},
                                "agent_scene_review_withdrawn");
    }

    void EditorWorkspaceController::HandleDocumentCommandResult(const Result<SceneCommandResult> &result, const char *operation) {
        if (result.HasError()) {
            LOG_ERROR("editor.scene_document", "%s failed: %s", operation, result.ErrorValue().message.c_str());
            if (result.ErrorValue().code.Value() == SceneDocumentErrors::ObjectLocked.code.Value()) {
                m_notifications.Publish("scene", NotificationSeverity::Warning,
                                        Localized("workspace.hierarchy.locked_edit_blocked",
                                                  "Unlock the object or its parent before editing it."),
                                        Localized("workspace.hierarchy.locked_edit_blocked_title", "Object is locked"),
                                        "scene_object_locked");
            }
            CancelObjectTransformPreview();
            CancelLightComponentPreview();
            return;
        }
        const SceneCommandResult &committed = result.Value();
        if (!committed.committed) {
            CancelObjectTransformPreview();
            CancelLightComponentPreview();
            return;
        }
        // A new edit after Undo can advance past the approved state before the next autosave tick.
        using Checkpoint = SceneDocumentState::ApprovalCheckpoint;
        auto &checkpoint = SceneState().approvalCheckpoint;
        if (m_sceneAutosaveFingerprint && checkpoint != Checkpoint::None) {
            if (committed.kind == DocumentChangeKind::Undone && committed.state < m_lastAutosavedState)
                checkpoint = Checkpoint::Undone;
            else if (committed.kind == DocumentChangeKind::Redone && committed.state == m_lastAutosavedState)
                checkpoint = Checkpoint::Recorded;
        }
        std::optional<std::uint64_t> conflictBase;
        if (const auto &review = SceneState().agentReview) {
            const auto base = review->context.revision;
            if (!review->context.cancellation.IsCancellationRequested() && review->owner.CheckCurrent().HasValue() &&
                base == m_viewModel->documentRevision.value && base < committed.revision.value)
                conflictBase = base;
            CancelObjectTransformPreview();
        }
        m_viewport.ClearTransformPreview();
        m_viewport.ClearLightPreview();
        m_dataBus.Publish(SceneDocumentChangedEvent{committed.revision, committed.state, committed.kind, SceneState().document.IsDirty(),
                                                    committed.affectedObjects});
        m_selection.Reconcile();
        RefreshSceneProjections();
        if (conflictBase) {
            const auto pattern =
                Localized("workspace.viewport.agent_review.revision_conflict",
                          "The proposal was based on Scene revision {0}. The current revision is {1}. Review a new proposal to continue.");
            m_notifications.Publish("scene", NotificationSeverity::Warning,
                                    std::vformat(pattern, std::make_format_args(*conflictBase, committed.revision.value)), {},
                                    "agent_scene_review_revision_conflict");
        }
    }

    void EditorWorkspaceController::PreviewObjectTransform(const SceneObjectId object, const Math::Transform &transform) {
        const SceneObjectTransformUpdate update{object, transform};
        PreviewObjectTransforms(std::span{&update, 1});
    }

    void EditorWorkspaceController::PreviewObjectTransforms(const std::span<const SceneObjectTransformUpdate> updates) {
        if (SceneState().agentReview)
            CancelObjectTransformPreview();
        auto &viewportScene = m_viewportPublication->scene;
        const std::optional<Runtime::RuntimeSceneView> active = ReadAuthoredRuntimeScene();
        if (!active || viewportScene.runtimeSceneId != active->RuntimeId() || updates.empty())
            return;
        if (std::ranges::any_of(updates, [&](const SceneObjectTransformUpdate &update) {
            const std::optional<ResolvedSceneObjectEditorState> state =
                ResolveSceneObjectEditorState(SceneState().document.Objects(), update.object);
            return !state.has_value() || state->effectivelyLocked;
        }))
            return;

        std::vector<SceneObjectTransformPreview> previews;
        previews.reserve(updates.size());
        for (const SceneObjectTransformUpdate &update : updates)
            previews.emplace_back(update.object, update.localTransform);

        const std::vector<SceneObjectTransformPreview> previousPreviews = m_viewport.Current().transformPreviews;
        if (Result<void> applied = ApplyEditorViewportTransformPreview(*active, previews, viewportScene); applied.HasError()) {
            LOG_ERROR("editor.viewport", "Transform preview failed: %s", applied.ErrorValue().message.c_str());
            return;
        }
        if (Result<void> committed = m_viewport.SetTransformPreviews(previews); committed.HasError()) {
            if (const Result<void> restored = ApplyEditorViewportTransformPreview(*active, previousPreviews, viewportScene);
                restored.HasError()) {
                LOG_ERROR("editor.viewport", "Transform preview rollback failed: %s", restored.ErrorValue().message.c_str());
            }
            LOG_ERROR("editor.viewport", "Transform preview state failed: %s", committed.ErrorValue().message.c_str());
            return;
        }
        m_viewModel->primarySelectionPreviewWorldTransform.reset();
        if (m_viewModel->primarySelection.has_value()) {
            const auto instance = std::ranges::find(viewportScene.instanceObjects, *m_viewModel->primarySelection);
            if (instance != viewportScene.instanceObjects.end()) {
                const auto index = static_cast<std::size_t>(std::distance(viewportScene.instanceObjects.begin(), instance));
                m_viewModel->primarySelectionPreviewWorldTransform = viewportScene.instances[index].localToWorld;
            }
        }
        RefreshViewportLightProjection();
    }

    void EditorWorkspaceController::CancelObjectTransformPreview() {
        auto &viewportScene = m_viewportPublication->scene;
        const bool retiringReview = SceneState().agentReview.has_value();
        m_viewportPublication->xrReviewGhosts.reset();
        SceneState().agentReview.reset();
        m_viewModel->EditSceneReview().reset();
        const bool removedGhosts = retiringReview && ClearEditorViewportSceneReviewGhosts(viewportScene);
        const bool hasTransformPreview = !m_viewport.Current().transformPreviews.empty();
        if (!hasTransformPreview && !retiringReview)
            return;
        const std::optional<Runtime::RuntimeSceneView> active = ReadAuthoredRuntimeScene();
        bool restored = active && viewportScene.runtimeSceneId == active->RuntimeId();
        if (restored && hasTransformPreview) {
            const auto result = ApplyEditorViewportTransformPreview(*active, {}, viewportScene);
            restored = result.HasValue();
            if (!restored)
                LOG_ERROR("editor.viewport", "Transform preview cancellation failed: %s", result.ErrorValue().message.c_str());
        }
        if (!restored && !retiringReview)
            return;
        if (!restored) {
            // A retired proposal may never be reapplied to the replacement viewport.
            viewportScene = {};
            viewportScene.camera = m_viewport.Current().camera;
            m_activeRuntimeRevision = {};
        }
        if (removedGhosts || !restored)
            AdvanceViewportSceneRevision();
        m_viewport.ClearTransformPreview();
        m_viewModel->primarySelectionPreviewWorldTransform.reset();
        RefreshViewportLightProjection();
    }

    void EditorWorkspaceController::PreviewLightComponent(const SceneObjectId object, const Runtime::LightComponent &light) {
        if (const std::optional<ResolvedSceneObjectEditorState> editorState =
                ResolveSceneObjectEditorState(SceneState().document.Objects(), object);
            !editorState.has_value() || editorState->effectivelyLocked)
            return;
        if (SceneState().agentReview)
            CancelObjectTransformPreview();
        auto &viewportScene = m_viewportPublication->scene;
        const std::optional<Runtime::RuntimeSceneView> active = ReadAuthoredRuntimeScene();
        if (!active || viewportScene.runtimeSceneId != active->RuntimeId())
            return;

        const SceneObjectLightPreview preview{object, light};
        const std::optional<SceneObjectLightPreview> previousPreview = m_viewport.Current().lightPreview;
        if (Result<void> applied = ApplyEditorViewportLightPreview(*active, &preview, viewportScene); applied.HasError()) {
            LOG_ERROR("editor.viewport", "Light preview failed: %s", applied.ErrorValue().message.c_str());
            return;
        }
        if (Result<void> committed = m_viewport.SetLightPreview(preview); committed.HasError()) {
            const SceneObjectLightPreview *previous = previousPreview.has_value() ? &*previousPreview : nullptr;
            if (const Result<void> restored = ApplyEditorViewportLightPreview(*active, previous, viewportScene); restored.HasError())
                LOG_ERROR("editor.viewport", "Light preview rollback failed: %s", restored.ErrorValue().message.c_str());
            LOG_ERROR("editor.viewport", "Light preview state failed: %s", committed.ErrorValue().message.c_str());
        }
        RefreshViewportLightProjection();
    }

    void EditorWorkspaceController::CancelLightComponentPreview() {
        if (!m_viewport.Current().lightPreview.has_value())
            return;
        auto &viewportScene = m_viewportPublication->scene;
        const std::optional<Runtime::RuntimeSceneView> active = ReadAuthoredRuntimeScene();
        if (!active || viewportScene.runtimeSceneId != active->RuntimeId())
            return;
        if (const Result<void> restored = ApplyEditorViewportLightPreview(*active, nullptr, viewportScene); restored.HasError()) {
            LOG_ERROR("editor.viewport", "Light preview cancellation failed: %s", restored.ErrorValue().message.c_str());
            return;
        }
        m_viewport.ClearLightPreview();
        RefreshViewportLightProjection();
    }

}  // namespace Horo::Editor
