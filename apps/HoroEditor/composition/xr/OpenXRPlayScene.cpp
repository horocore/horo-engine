#include "EditorVulkanXrViewportAccess.h"
#include "EditorXrTrackingRoot.h"
#include "Horo/Foundation/Assertions.h"
#include "Horo/Runtime/Render/RenderMaterialRasterTypes.h"
#include "Horo/Runtime/Render/RenderOriginScene.h"
#include "Horo/XR/XRSessionErrors.h"
#include "OpenXRPlayFrameState.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <new>

namespace Horo::Application::Internal {
    using namespace XR;
    using namespace XR::OpenXRInternal;

    /** @copydoc OpenXRPlayHost::QueryPlayPointing */
    Result<OpenXRPlayPointingResult> OpenXRPlayHost::QueryPlayPointing(const OpenXRWorldUiPointerFrame &frame,
                                                                       const std::span<Editor::EditorXrGeometryHit> hits) const {
        using Hits = Result<OpenXRPlayPointingResult>;
        const auto active = ReadPressedPointer(frame);
        if (!active)
            return Hits::Failure(MakeError(XRErrors::IdentityStale));
        if (!scene_ || !scene_->geometry)
            return Hits::Failure(MakeError(XRErrors::OperationUnavailable));
        return scene_->geometry->QueryPointing(active->sample.ray, hits);
    }

    namespace {
        /** @brief Checks that each mounted draw has an exact live entity and an authored object identity. */
        bool ResolveMountedDrawOwners(const Runtime::RuntimeSceneView &scene, const std::span<const Runtime::EntityRef> owners,
                                      const std::span<Render::RenderMotionObjectId> objects) {
            if (owners.size() != objects.size())
                return false;
            for (std::size_t index = 0; index < owners.size(); ++index) {
                const auto entity = scene.Get(owners[index]);
                if (entity.HasError() || !entity.Value().authoredObject)
                    return false;
                objects[index] = {entity.Value().authoredObject->value};
            }
            return true;
        }

        /** @brief Describes the exact selected queue's acquired/released color tuple from existing renderer policy. */
        Render::RenderGraphLogicalState ProjectionAcquired(const Render::RenderQueueId queue) noexcept {
            return {Render::RenderGraphSynchronizationAccess::ReadWrite, Render::RenderGraphSynchronizationOperation::ColorAttachment,
                    Render::RenderGraphPipelineScope::Graphics, Render::RenderGraphTextureLayout::ColorAttachment, queue};
        }

        /** @brief Keeps the existing layout and access state while returning authority to the external image owner. */
        Render::RenderGraphLogicalState NativeRelease(Render::RenderGraphLogicalState acquired) noexcept {
            acquired.scope = Render::RenderGraphPipelineScope::External;
            return acquired;
        }

        /** @brief Projects the actual selected writer into the viewport's cold motion/depth graph tuple. */
        Editor::EditorVulkanXrViewportAccess::AuxiliaryPlan PairedTargets(const OpenXRProjectionWriter &writer,
                                                                          const Render::RenderGraphLogicalState acquired) noexcept {
            auto depth = acquired;
            depth.operation = Render::RenderGraphSynchronizationOperation::DepthStencilAttachment;
            depth.layout = Render::RenderGraphTextureLayout::DepthStencilAttachment;
            return {{writer.motion, acquired, NativeRelease(acquired)},
                    {writer.depth, depth, NativeRelease(depth)},
                    writer.selection.eyeExtents};
        }
    }  // namespace

    class OpenXRPlayHost::SceneCandidate final : public Runtime::SceneActivationCandidate {
    public:
        SceneCandidate(OpenXRPlayHost &host, std::shared_ptr<SceneState> state, const bool retirement = false)
            : host_(&host), state_(std::move(state)), retirement_(retirement) {}

        SceneCandidate(OpenXRPlayHost &host, const Runtime::SceneRuntimeId retired) : host_(&host), retired_(retired), retirement_(true) {}

        Result<void> ValidatePublication() const override {
            if (retirement_) {
                if (!state_)
                    return retired_.IsValid() && host_->retiredScene_ == retired_
                               ? Result<void>::Success()
                               : Result<void>::Failure(MakeError(XRErrors::IdentityStale));
                if (host_->retiredScene_ == state_->scene && state_->retiring)
                    return Result<void>::Success();
                if (host_->scene_ != state_ || (!state_->published && !state_->retiring))
                    return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
                return Result<void>::Success();
            }
            return state_->Validate(*host_);
        }

        void Publish() noexcept override {
            if (retirement_) {
                if (state_)
                    state_->Retire(*host_);
                return;
            }
            state_->Publish(*host_);
        }

        void Shutdown() noexcept override {
            if (!retirement_)
                state_->Retire(*host_);
        }

    private:
        OpenXRPlayHost *host_;
        std::shared_ptr<SceneState> state_;
        Runtime::SceneRuntimeId retired_;
        bool retirement_;
    };

    class OpenXRPlayHost::SceneParticipant final : public Runtime::SceneActivationParticipant {
    public:
        SceneParticipant(OpenXRPlayHost &host, Editor::EditorMountedXrGeometryCapture mounted)
            : host_(&host), mounted_(std::move(mounted)) {}

        Result<std::unique_ptr<Runtime::SceneActivationCandidate>> Prepare(const Runtime::RuntimeSceneDefinition &definition,
                                                                           const Runtime::RuntimeSceneView &scene) override {
            auto prepared = PrepareCurrent(definition, scene);
            if (prepared.HasError())
                return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Failure(prepared.ErrorValue());
            auto state = std::move(prepared).Value();
            try {
                return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Success(std::make_unique<SceneCandidate>(*host_, state));
            } catch (...) {
                state->Retire(*host_);
                throw;  // Preserve the original allocation/provider exception; physical debt stays with the App.
            }
        }

        Result<std::unique_ptr<Runtime::SceneActivationCandidate>> PrepareRetirement(const Runtime::RuntimeSceneView &scene) override {
            // Capture the immutable identity before candidate allocation; no Scene borrow escapes this call.
            const auto identity = scene.RuntimeId();
            if (host_->retiredScene_ == identity && identity.IsValid())
                return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Success(
                    std::make_unique<SceneCandidate>(*host_, identity));
            if (!host_->scene_ || host_->scene_->scene != identity)
                return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Failure(MakeError(XRErrors::IdentityStale));
            return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Success(
                std::make_unique<SceneCandidate>(*host_, host_->scene_, true));
        }

    private:
        /** @brief Prepares the exact Scene/native candidate under the existing host rollback scope. */
        [[nodiscard]] Result<std::shared_ptr<SceneState>> PrepareCurrent(const Runtime::RuntimeSceneDefinition &definition,
                                                                         const Runtime::RuntimeSceneView &candidate);
        /** @brief Prepares geometry and calibration from the same mounted World occurrence. */
        [[nodiscard]] Result<std::shared_ptr<SceneState>> PrepareMounted(const Runtime::RuntimeSceneView &candidate) const;
        OpenXRPlayHost *host_;
        Editor::EditorMountedXrGeometryCapture mounted_;
    };

    /** @copydoc OpenXRPlayHost::SceneGeometry::ValidateSource */
    Result<void> OpenXRPlayHost::SceneGeometry::ValidateSource() const {
        if (revoked)
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        if (authored)
            return authored->ValidateSource();
        if (!mounted || !sourceScene.IsCurrent())
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        const auto origin = mounted->origin.Get();
        return origin.HasError() ? Result<void>::Failure(origin.ErrorValue()) : Result<void>::Success();
    }

    /** @copydoc OpenXRPlayHost::SceneGeometry::IsMountedSourceCurrent */
    bool OpenXRPlayHost::SceneGeometry::IsMountedSourceCurrent() const noexcept {
        return !mounted || (!revoked && sourceScene.IsCurrent() && mounted->origin.IsCurrent());
    }

    /** @copydoc OpenXRPlayHost::SceneGeometry::Update */
    Result<void> OpenXRPlayHost::SceneGeometry::Update(const Runtime::RuntimeSceneView &scene) {
        if (authored) {
            const auto updated = authored->Update(scene);
            if (updated.HasError())
                return Result<void>::Failure(updated.ErrorValue());
            sourceScene = scene;
            return Result<void>::Success();
        }
        if (!scene.IsCurrent() || !sourceScene.SameIncarnation(scene))
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        return ValidateSource();
    }

    /** @copydoc OpenXRPlayHost::SceneGeometry::Resources */
    std::span<const Render::RenderMeshResourceView> OpenXRPlayHost::SceneGeometry::Resources() const noexcept {
        return authored ? authored->Resources() : mounted->scene.meshResources;
    }

    /** @copydoc OpenXRPlayHost::SceneGeometry::Instances */
    std::span<const Render::RenderStaticMeshInstance> OpenXRPlayHost::SceneGeometry::Instances() const noexcept {
        return authored ? authored->Instances() : mounted->scene.instances;
    }

    /** @copydoc OpenXRPlayHost::SceneGeometry::MotionObjects */
    std::span<const Render::RenderMotionObjectId> OpenXRPlayHost::SceneGeometry::MotionObjects() const noexcept {
        return authored ? authored->MotionObjects() : std::span<const Render::RenderMotionObjectId>{};
    }

    /** @copydoc OpenXRPlayHost::SceneGeometry::QueryPointing */
    Result<OpenXRPlayPointingResult> OpenXRPlayHost::SceneGeometry::QueryPointing(const Math::Ray &ray,
                                                                                  const std::span<Editor::EditorXrGeometryHit> hits) const {
        using Hits = Result<OpenXRPlayPointingResult>;
        const auto revision = sourceScene.StructuralRevision();
        if (revision == 0)
            return Hits::Failure(MakeError(XRErrors::IdentityStale));
        if (const auto valid = ValidateSource(); valid.HasError())
            return Hits::Failure(valid.ErrorValue());
        const auto instances = Instances();
        const auto count =
            authored ? authored->QueryPointing(ray, hits)
                     : Editor::XrSceneDetail::QueryPointingDraws(ray, instances, std::span{mountedObjects}.first(instances.size()),
                                                                 Resources(), hits);
        if (count.HasError())
            return Hits::Failure(count.ErrorValue());
        return Hits::Success({count.Value(), revision, static_cast<bool>(mounted)});
    }

    /** @copydoc OpenXRPlayHost::SceneGeometry::Revoke */
    void OpenXRPlayHost::SceneGeometry::Revoke() noexcept {
        revoked = true;
        if (authored)
            authored->Revoke();
    }

    /** @copydoc OpenXRPlayHost::MakeSceneParticipant */
    std::unique_ptr<Runtime::SceneActivationParticipant> OpenXRPlayHost::MakeSceneParticipant(
        Editor::EditorMountedXrGeometryCapture mounted) {
        return std::make_unique<SceneParticipant>(*this, std::move(mounted));
    }

    /** @copydoc OpenXRPlayHost::OwnsEditorPreview */
    bool OpenXRPlayHost::OwnsEditorPreview() const noexcept {
        return scene_ && scene_->purpose == ScenePurpose::EditorPreview;
    }

    /** @copydoc OpenXRPlayHost::EditorPreviewGeometryCurrent */
    bool OpenXRPlayHost::EditorPreviewGeometryCurrent() const noexcept {
        if (!scene_->geometry->sourceScene.IsCurrent())
            return false;
        try {
            return scene_->geometry->ValidateSource().HasValue();
        } catch (...) {
            return false;
        }
    }

    /** @copydoc OpenXRPlayHost::HasCurrentEditorPreview */
    bool OpenXRPlayHost::HasCurrentEditorPreview(const XRSessionSnapshot &session) const noexcept {
        if (closing_ || eventsPending_ || !input_.admitted || input_.play != Editor::EditorPlayState::Idle || !OwnsEditorPreview() ||
            !scene_->published || scene_->retiring || !session.admitsFrames || !session.admitsActions ||
            !session.capabilityRevision.IsValid() || session.session != scene_->session)
            return false;
        const auto &world = scene_->worldReference;
        return world.id.IsValid() && world.id.session == session.session && world.kind == XRSpaceKind::World &&
               world.worldOriginRevision == input_.origin && EditorPreviewGeometryCurrent();
    }

    /** @copydoc OpenXRPlayHost::WithdrawEditorPreviewEvidence */
    void OpenXRPlayHost::WithdrawEditorPreviewEvidence() noexcept {
        if (!OwnsEditorPreview() || !scene_->editorPreview)
            return;
        scene_->editorPreview->cancellation.RequestCancellation();
        scene_->editorPreview.reset();
    }

    /** @copydoc OpenXRPlayHost::ReconcileEditorPreviewEvidence */
    void OpenXRPlayHost::ReconcileEditorPreviewEvidence(const bool trackedPrediction) {
        if (!OwnsEditorPreview())
            return;
        const auto session = sessions_->Snapshot();
        const bool current = HasCurrentEditorPreview(session);
        auto &publication = scene_->editorPreview;
        if (publication && (!current || publication->capabilities != session.capabilityRevision ||
                            publication->world != scene_->worldReference || publication->cancellation.Token().IsCancellationRequested()))
            WithdrawEditorPreviewEvidence();
        if (trackedPrediction && current && !publication)
            publication.emplace(SceneState::EditorPreviewPublication{session.capabilityRevision, scene_->worldReference,
                                                                     CancellationSource{scene_->preparationCancellation.Token()}});
    }

    /** @copydoc OpenXRPlayHost::ReconcileEditorPreview */
    Result<void> OpenXRPlayHost::ReconcileEditorPreview(const Runtime::RuntimeSceneView *preview,
                                                        const Editor::EditorXrSceneReviewGhosts *ghosts) {
        if (auto lane = Lane(); lane.HasError())
            return lane;
        if (!preview) {
            const auto retired = RetireEditorPreview();
            return retired.HasError() ? Result<void>::Failure(retired.ErrorValue()) : Result<void>::Success();
        }
        if (input_.play != Editor::EditorPlayState::Idle || (scene_ && !OwnsEditorPreview()))
            return Result<void>::Success();
        if (!preview->IsCurrent())
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        const EditorPreviewRevision revision{preview->RuntimeId(), preview->DefinitionRevision(), preview->StructuralRevision()};
        const Operation operation{*this};
        if (scene_) {
            const auto &source = scene_->geometry->sourceScene;
            if (!scene_->retiring && source.SameIncarnation(*preview) && source.StructuralRevision() == revision.structural &&
                EditorPreviewGeometryCurrent()) {
                scene_->ReconcileEditorReviewGhosts(ghosts);
                return Result<void>::Success();
            }
            scene_->Retire(*this);
            const auto retired = SceneState::ProgressRetirement(*this);
            if (retired.HasError())
                return Result<void>::Failure(retired.ErrorValue());
            return Result<void>::Success();
        }
        if (failedEditorPreview_ == revision || !input_.port || !input_.geometry || input_.editorPreviewNeutralPending ||
            setupCleanupPending_ || queuedSetupTest_.value)
            return Result<void>::Success();
        if (instanceLost_) {
            failedEditorPreview_ = revision;
            return Result<void>::Failure(MakeError(XRErrors::RuntimeUnavailable));
        }
        if (auto admitted = AdmitReferenceReplacement(); admitted.HasError())
            return admitted;
        failedEditorPreview_ = revision;
        const auto prepared = PrepareAuthoredScene(*preview, ScenePurpose::EditorPreview);
        if (prepared.HasError())
            return Result<void>::Failure(prepared.ErrorValue());
        prepared.Value()->Publish(*this);
        scene_->ReconcileEditorReviewGhosts(ghosts);
        failedEditorPreview_.reset();
        return Result<void>::Success();
    }

    /** @copydoc OpenXRPlayHost::RetireEditorPreview */
    Result<bool> OpenXRPlayHost::RetireEditorPreview() {
        if (auto lane = Lane(); lane.HasError())
            return Result<bool>::Failure(lane.ErrorValue());
        failedEditorPreview_.reset();
        if (!OwnsEditorPreview())
            return Result<bool>::Success(!input_.editorPreviewNeutralPending);
        const Operation operation{*this};
        scene_->Retire(*this);
        const auto retired = SceneState::ProgressRetirement(*this);
        if (retired.HasError())
            return retired;
        return Result<bool>::Success(retired.Value() && !input_.editorPreviewNeutralPending);
    }

    /** @copydoc OpenXRPlayHost::ReadEditorPreview */
    std::optional<OpenXREditorPreviewEvidence> OpenXRPlayHost::ReadEditorPreview() const noexcept {
        if (std::this_thread::get_id() != lane_ || busy_ || !OwnsEditorPreview() || !scene_->editorPreview)
            return std::nullopt;
        const auto session = sessions_->Snapshot();
        const auto &publication = *scene_->editorPreview;
        if (!HasCurrentEditorPreview(session) || publication.capabilities != session.capabilityRevision ||
            publication.world != scene_->worldReference) {
            publication.cancellation.RequestCancellation();
            return std::nullopt;
        }
        const auto token = publication.cancellation.Token();
        if (token.IsCancellationRequested())
            return std::nullopt;
        return OpenXREditorPreviewEvidence{session.session,
                                           publication.world,
                                           publication.capabilities,
                                           scene_->scene,
                                           scene_->geometry->sourceScene.DefinitionRevision(),
                                           token};
    }

    /** @copydoc OpenXRPlayHost::UpdateScene */
    Result<void> OpenXRPlayHost::UpdateScene(const Runtime::RuntimeSceneView &scene) {
        if (auto lane = Lane(); lane.HasError())
            return lane;
        if (!scene_ || OwnsEditorPreview() || !scene_->published || scene_->retiring || scene_->scene != scene.RuntimeId())
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        if (auto updated = scene_->geometry->Update(scene); updated.HasError()) {
            scene_->Retire(*this);
            return Result<void>::Failure(updated.ErrorValue());
        }
        return Result<void>::Success();
    }

    /** @copydoc OpenXRPlayHost::Prepare */
    Result<void> OpenXRPlayHost::Prepare(const XRSessionPreparation stage, const XRSessionId &candidate, const XRFeaturePlan &plan) {
        if (!scene_ || scene_->retiring || !scene_->projection || &plan != &scene_->projection->plan ||
            (scene_->session.IsValid() && scene_->session != candidate))
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        scene_->session = candidate;  // Only the canonical lifecycle supplied this identity.
        switch (stage) {
            using enum Horo::XR::XRSessionPreparation;
            case NativeSessionAndSwapchains: {
                if (auto activated = composition_.session.ActivateSession(candidate, scene_->projection->capabilities, plan);
                    activated.HasError())
                    return activated;
                return PrepareFrameResources(candidate, scene_->projection->color);
            }
            case RendererTargets:
                return scene_->PrepareRenderer(*this, plan);
            case InputAndUi: {
                input_.coordinator = std::make_unique<XRActionBindingCoordinator>(candidate, static_cast<IXRBindingNeutralizer &>(*this));
                if (auto bound = composition_.session.BindInput(candidate, *input_.coordinator, *input_.router, *composition_.bindings);
                    bound.HasError())
                    return bound;
                const auto &limits = scene_->projection->capabilities.Limits();
                const auto hands = plan.Decision(XRCapability::HandTracking).state;
                const auto jointLimit = hands == XRFeatureDecisionState::Required || hands == XRFeatureDecisionState::OptionalEnabled
                                            ? XRHandTrackingHardLimits::MaximumJoints
                                            : 0U;
                const auto poseLimit = 5U + (jointLimit ? XRHandTrackingHardLimits::MaximumHands : 0U);
                return tracking_.Bind(candidate, {limits.maximumDevices, poseLimit, limits.maximumActions, jointLimit}, input_.origin);
            }
            case PlatformLoader:
            case InstanceSystem:
            case RendererCompatibility:
            case CapabilitiesAndSpaces:
                return scene_->geometry->ValidateSource();
            case Count:
                return Result<void>::Failure(MakeError(XRErrors::OperationInvalid));
        }
        return Result<void>::Failure(MakeError(XRErrors::OperationInvalid));
    }

    /** @copydoc OpenXRPlayHost::SceneState::RenderDrawCapacity */
    std::size_t OpenXRPlayHost::SceneState::RenderDrawCapacity() const noexcept {
        const auto base = geometry->Instances().size();
        return purpose == ScenePurpose::EditorPreview
                   ? std::min(Render::MaximumMaterialRasterDraws, base + Editor::EditorXrSceneReviewGhosts::MaximumDraws)
                   : base;
    }

    /** @copydoc OpenXRPlayHost::SceneState::ReconcileEditorReviewGhosts */
    void OpenXRPlayHost::SceneState::ReconcileEditorReviewGhosts(const Editor::EditorXrSceneReviewGhosts *ghosts) {
        if (!ghosts || !ghosts->review || ghosts->lifetime == CancellationToken{} || ghosts->lifetime.IsCancellationRequested() ||
            ghosts->scene != scene || ghosts->definitionRevision != geometry->sourceScene.DefinitionRevision()) {
            editorReviewGhosts.reset();
            return;
        }
        if (editorReviewGhosts && editorReviewGhosts->review == ghosts->review && editorReviewGhosts->lifetime == ghosts->lifetime)
            return;
        auto &batch = editorReviewGhosts.emplace(ghosts->review, ghosts->lifetime, std::vector<Render::RenderStaticMeshInstance>{});
        const auto base = geometry->Instances();
        const auto capacity = RenderDrawCapacity();
        if (ghosts->draws.empty() || base.size() > capacity || ghosts->draws.size() > capacity - base.size())
            return;
        const auto resources = geometry->Resources();
        if (!std::ranges::all_of(ghosts->draws, [resources](const auto &draw) {
            return draw.IsValid() && draw.presentation.tintStrength > 0.0F && draw.material == Render::CoreDefaultMaterial &&
                   std::ranges::find(resources, draw.mesh, &Render::RenderMeshResourceView::handle) != resources.end();
        }))
            return;
        try {
            batch.draws.reserve(base.size() + ghosts->draws.size());
            batch.draws.insert(batch.draws.end(), base.begin(), base.end());
            batch.draws.insert(batch.draws.end(), ghosts->draws.begin(), ghosts->draws.end());
        } catch (const std::bad_alloc &) {
            batch.draws.clear();
        }
    }

    /** @copydoc OpenXRPlayHost::SceneState::PrewarmRenderer */
    Result<void> OpenXRPlayHost::SceneState::PrewarmRenderer(OpenXRPlayHost &host, OpenXRProjectionDraft &draft) {
        using Viewport = Editor::EditorVulkanXrViewportAccess;
        auto &viewport = host.composition_.viewport;
        const auto &writer = draft.writer;
        if (!writer || !Viewport::CanPrepareReduction(viewport, writer->depth.format))
            return Result<void>::Success();
        if (auto source = geometry->ValidateSource(); source.HasError())
            return source;
        const auto device = Viewport::Device(viewport);
        if (device.HasError())
            return Result<void>::Failure(device.ErrorValue());
        const auto acquired = ProjectionAcquired(device.Value().graphicsIdentity);
        auto ready = Viewport::PreparePairedTargets(viewport, geometry->Resources(), draft.color, acquired, NativeRelease(acquired),
                                                    PairedTargets(*writer, acquired), RenderDrawCapacity());
        if (ready.HasValue()) {
            prewarmedRenderer.emplace(std::move(ready).Value());
            return Result<void>::Success();
        }
        // A failed paired allocation uses ordinary preparation; this private owner still retires every partial allocation.
        draft.writer.reset();
        return Viewport::Retire(viewport);
    }

    /** @copydoc OpenXRPlayHost::SceneState::PrepareRenderer */
    Result<void> OpenXRPlayHost::SceneState::PrepareRenderer(OpenXRPlayHost &host, const XRFeaturePlan &plan) {
        using Viewport = Editor::EditorVulkanXrViewportAccess;
        auto &viewport = host.composition_.viewport;
        if (prewarmedRenderer)
            return Viewport::IsPrepared(viewport, *prewarmedRenderer) ? Result<void>::Success()
                                                                      : Result<void>::Failure(MakeError(XRErrors::CapabilityStale));
        const auto device = Viewport::Device(viewport);
        if (device.HasError())
            return Result<void>::Failure(device.ErrorValue());
        const auto acquired = ProjectionAcquired(device.Value().graphicsIdentity);
        const auto prepare = [&](const Viewport::AuxiliaryPlan *auxiliary) {
            return Viewport::Prepare(viewport, geometry->Resources(), projection->color, acquired, NativeRelease(acquired),
                                     host.WantsMotionHistory(plan), auxiliary, RenderDrawCapacity());
        };
        if (const auto &writer = projection->writer) {
            const auto auxiliary = PairedTargets(*writer, acquired);
            if (prepare(&auxiliary).HasValue())
                return Result<void>::Success();
            // The Scene retains the native writer children through normal teardown while using ordinary projection.
            projection->writer.reset();
            if (auto retired = Viewport::Retire(viewport); retired.HasError())
                return retired;
        }
        return prepare(nullptr);
    }

    /** @copydoc OpenXRPlayHost::Release */
    void OpenXRPlayHost::Release(const XRSessionPreparation, const XRSessionId &session) noexcept {
        // A failed activation transfers its partial native debt to the SAME App owner. Never destroy native children
        // or outgoing Scene storage from this noexcept lifecycle callback, and never infer quiescence from rollback.
        if (scene_ && scene_->session == session) {
            scene_->retiring = true;
            scene_->geometry->Revoke();
            input_.admitted = false;
            tracking_.Revoke();
        }
    }

    /** @copydoc OpenXRPlayHost::Neutralize */
    void OpenXRPlayHost::Neutralize(const XRSessionId &, std::uint64_t) noexcept {
        CancelAuthoredLocomotion();
        tracking_.Revoke();  // Input's ONE actual cutoff owns the neutral commit; callbacks cannot commit Gameplay input.
    }

    /** @copydoc OpenXRPlayHost::AdmitReferenceReplacement */
    Result<void> OpenXRPlayHost::AdmitReferenceReplacement() const {
        if (!lastReferenceChange_)
            return Result<void>::Success();
        const auto now = clock_.ReadRetiredSessionTime(discoveryAttempt_);
        if (now.HasError())
            return Result<void>::Failure(now.ErrorValue());
        if (now.Value() < lastReferenceChange_->effectiveTime)
            return Result<void>::Failure(
                MakeError(XRErrors::OperationUnavailable, "Wait for the runtime reference-space change before restarting XR Play."));
        return Result<void>::Success();
    }

    /** @copydoc OpenXRPlayHost::SceneParticipant::PrepareCurrent */
    Result<std::shared_ptr<OpenXRPlayHost::SceneState>> OpenXRPlayHost::SceneParticipant::PrepareCurrent(
        const Runtime::RuntimeSceneDefinition &definition, const Runtime::RuntimeSceneView &candidate) {
        auto &owner = *host_;
        using Output = Result<std::shared_ptr<SceneState>>;
        if (auto lane = owner.Lane(); lane.HasError())
            return Output::Failure(lane.ErrorValue());
        if (owner.instanceLost_)
            return Output::Failure(MakeError(XRErrors::RuntimeUnavailable, "Reopen the editor to select a fresh XR instance and device."));
        if (owner.setupCleanupPending_)
            return Output::Failure(MakeError(XRSessionErrors::SetupCleanupPending));
        if (owner.input_.editorPreviewNeutralPending)
            return Output::Failure(MakeError(XRErrors::OperationUnavailable));
        if (owner.scene_ || !owner.input_.port || !owner.input_.router || candidate.DefinitionRevision() != definition.Revision())
            return Output::Failure(MakeError(XRErrors::OperationIncompatible));
        const Operation operation{owner};
        if (auto ready = owner.AdmitReferenceReplacement(); ready.HasError())
            return Output::Failure(ready.ErrorValue());
        if (mounted_)
            return PrepareMounted(candidate);
        return owner.PrepareAuthoredScene(candidate, ScenePurpose::Play);
    }

    /** @copydoc OpenXRPlayHost::PrepareAuthoredScene */
    Result<std::shared_ptr<OpenXRPlayHost::SceneState>> OpenXRPlayHost::PrepareAuthoredScene(const Runtime::RuntimeSceneView &candidate,
                                                                                             const ScenePurpose purpose) {
        using Output = Result<std::shared_ptr<SceneState>>;
        if (!input_.geometry)
            return Output::Failure(MakeError(XRErrors::OperationIncompatible));
        using enum Editor::EditorXrGeometryCapture;
        const auto capture = purpose == ScenePurpose::EditorPreview ? AuthoredAndReviewPrimitives : AuthoredOnly;
        auto geometry = input_.geometry->Capture(candidate.DefinitionRevision(), candidate, capture);
        if (geometry.HasError())
            return Output::Failure(geometry.ErrorValue());
        auto root = Editor::ResolveXrTrackingRoot(candidate, composition_.trackingRoot);
        if (root.HasError())
            return Output::Failure(root.ErrorValue());
        // This revision derives from the actual canonical Scene occurrence; no parallel Scene/origin counter is issued.
        const auto sceneIdentity = candidate.RuntimeId();
        auto origin = XRWorldOriginRevision::Create(sceneIdentity.value);
        if (origin.HasError())
            return Output::Failure(origin.ErrorValue());

        auto state = std::make_shared<SceneState>();
        state->purpose = purpose;
        state->scene = sceneIdentity;
        state->geometry.emplace(SceneGeometry{.authored = std::move(geometry).Value(), .sourceScene = candidate});
        return StageScene(std::move(state), {origin.Value(), XRSpaceKind::Local, root.Value()});
    }

    /** @copydoc OpenXRPlayHost::SceneParticipant::PrepareMounted */
    Result<std::shared_ptr<OpenXRPlayHost::SceneState>> OpenXRPlayHost::SceneParticipant::PrepareMounted(
        const Runtime::RuntimeSceneView &candidate) const {
        using Output = Result<std::shared_ptr<SceneState>>;
        const auto root = host_->composition_.trackingRoot;
        const auto captured = mounted_(candidate, root);
        if (captured.HasError())
            return Output::Failure(captured.ErrorValue());
        const auto &[geometry, trackingRoot, originFromLocal, drawEntities] = captured.Value();
        if (trackingRoot != root || !geometry || !candidate.IsCurrent() ||
            geometry->scene.lightSceneDomain != candidate.RuntimeId().value || !geometry->view.IsValid())
            return Output::Failure(MakeError(XRErrors::IdentityStale));
        constexpr auto maximum = Editor::PreparedEditorXrGeometry::MaximumInstances;
        if (geometry->scene.instances.size() > maximum || geometry->scene.meshResources.size() > maximum)
            return Output::Failure(MakeError(XRErrors::CapacityExceeded));
        if (!geometry->scene.IsValid())
            return Output::Failure(MakeError(XRErrors::OperationInvalid));
        const auto origin = geometry->origin.Get();
        if (origin.HasError())
            return Output::Failure(origin.ErrorValue());
        const auto revision = XRWorldOriginRevision::Create(origin.Value().Binding().revision.Value());
        if (revision.HasError())
            return Output::Failure(revision.ErrorValue());
        constexpr float localExtent = static_cast<float>(WorldStreaming::OriginFrame::MaximumLocalHalfExtentMillimeters) / 1000.0F;
        const auto &offset = originFromLocal.translation;
        if (originFromLocal.scale != Math::Vec3{1, 1, 1} || originFromLocal.TryToMatrix().HasError() ||
            std::max({std::abs(offset.x), std::abs(offset.y), std::abs(offset.z)}) > localExtent)
            return Output::Failure(MakeError(XRErrors::PoseInvalid, "Mounted World tracking placement must be finite and rigid."));
        auto state = std::make_shared<SceneState>();
        state->scene = candidate.RuntimeId();
        auto &source = state->geometry.emplace(SceneGeometry{.mounted = geometry, .sourceScene = candidate});
        if (!ResolveMountedDrawOwners(candidate, drawEntities, std::span{source.mountedObjects}.first(geometry->scene.instances.size())))
            return Output::Failure(MakeError(XRErrors::IdentityStale, "Mounted XR draw owners do not match the candidate Scene."));
        return host_->StageScene(std::move(state), {revision.Value(), XRSpaceKind::Local, originFromLocal});
    }

    /** @copydoc OpenXRPlayHost::StageScene */
    Result<std::shared_ptr<OpenXRPlayHost::SceneState>> OpenXRPlayHost::StageScene(std::shared_ptr<SceneState> state,
                                                                                   const NativeTrackingSpaceRequest &tracking) {
        using Output = Result<std::shared_ptr<SceneState>>;
        input_.origin = tracking.origin;
        scene_ = state;
        try {
            if (auto prepared = state->PrepareResources(*this, tracking); prepared.HasError()) {
                state->Retire(*this);
                return Output::Failure(prepared.ErrorValue());
            }
        } catch (...) {
            state->Retire(*this);
            throw;
        }
        return Output::Success(std::move(state));
    }

    /** @copydoc OpenXRPlayHost::SceneState::PrepareResources */
    Result<void> OpenXRPlayHost::SceneState::PrepareResources(OpenXRPlayHost &host, const NativeTrackingSpaceRequest &tracking) {
        const auto cancellation = preparationCancellation.Token();
        if (cancellation.IsCancellationRequested())
            return Result<void>::Failure(MakeError(XRSessionErrors::ActivationCancelled));
        const bool play = purpose == ScenePurpose::Play;
        const bool planeConsent = play && std::exchange(host.planesArmed_, false);
        const bool anchorConsent = play && std::exchange(host.spatialAnchorArmed_, false);
        const bool anchorStorageConsent = play && std::exchange(host.anchorStorageArmed_, false);
        const bool gazeConsent = play && std::exchange(host.gazeArmed_, false);
        gazeRenderingConsent = play && std::exchange(host.gazeRenderingArmed_, false) && gazeConsent;
        if (play)
            passthroughGrant = std::exchange(host.passthroughArmed_, std::nullopt);
        if (auto prepared = host.composition_.session.PrepareInput(*host.input_.port, *host.input_.router, *host.composition_.bindings,
                                                                   tracking, gazeConsent);
            prepared.HasError())
            return Result<void>::Failure(prepared.ErrorValue());
        if (cancellation.IsCancellationRequested())
            return Result<void>::Failure(MakeError(XRSessionErrors::ActivationCancelled));
        host.composition_.session.SetPlaneCaptureConsent(planeConsent);
        if (auto consent = host.composition_.session.SetSpatialAnchorConsent(anchorConsent, anchorStorageConsent, host.sessions_);
            consent.HasError())
            return consent;
        auto preparedProjection = host.composition_.session.PrepareProjection(host.composition_.frontend, host.composition_.viewport,
                                                                              *host.composition_.bindings);
        if (preparedProjection.HasError())
            return Result<void>::Failure(preparedProjection.ErrorValue());
        auto draft = std::move(preparedProjection).Value();
        if (geometry->mounted)
            draft.writer.reset();  // Mounted geometry has no issued per-draw history identity.
        if (cancellation.IsCancellationRequested())
            return Result<void>::Failure(MakeError(XRSessionErrors::ActivationCancelled));
        if (auto warmed = PrewarmRenderer(host, draft); warmed.HasError())
            return warmed;
        if (auto staged = StageWriter(host, draft); staged.HasError())
            return staged;
        if (auto staged = StageFixedFoveation(host, draft); staged.HasError())
            return staged;
        const auto *provider = preparedWriter && preparedWriter->preparedProvider ? &*preparedWriter->preparedProvider : nullptr;
        auto finalized = host.composition_.session.FinalizeProjection(std::move(draft), provider);
        if (finalized.HasError())
            return Result<void>::Failure(finalized.ErrorValue());
        projection.emplace(std::move(finalized).Value());
        const auto &facts = *projection;
        auto activatedSession = host.sessions_->Activate(facts.capabilities, facts.capabilities.System(), facts.capabilities.Revision(),
                                                         facts.plan, cancellation);
        if (activatedSession.HasError())
            return Result<void>::Failure(activatedSession.ErrorValue());
        activated = true;
        if (session != activatedSession.Value())
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        if (auto finished = host.FinishFrameResources(activatedSession.Value(), facts.capabilities); finished.HasError())
            return Result<void>::Failure(finished.ErrorValue());
        auto observedReferences = host.composition_.session.References(session);
        if (observedReferences.HasError())
            return Result<void>::Failure(observedReferences.ErrorValue());
        references = std::move(observedReferences).Value();
        auto observedWorld = host.composition_.session.WorldSpace(session);
        if (observedWorld.HasError())
            return Result<void>::Failure(observedWorld.ErrorValue());
        worldReference = std::move(observedWorld).Value();
        if (geometry->mounted) {
            if (!tracking.worldFromBase)
                return Result<void>::Failure(MakeError(XRErrors::PoseInvalid));
            if (auto calibrated = CalibrateMounted(host, *tracking.worldFromBase); calibrated.HasError()) {
                host.RevokeNativeOwnerAdmission(PoseLocationOwnerLoss(calibrated.ErrorValue()));
                return calibrated;
            }
        }
        if (auto valid = Validate(host); valid.HasError())
            return Result<void>::Failure(valid.ErrorValue());
        return Result<void>::Success();
    }

    /** @copydoc OpenXRPlayHost::SceneState::CalibrateMounted */
    Result<void> OpenXRPlayHost::SceneState::CalibrateMounted(const OpenXRPlayHost &host, const Math::Transform &placement) {
        if (auto current = geometry->ValidateSource(); current.HasError())
            return current;
        const auto now = host.clock_.RuntimeNow();
        if (now.HasError())
            return Result<void>::Failure(now.ErrorValue());
        const auto sample = host.composition_.session.ObserveReferenceCalibration(references.local, worldReference, now.Value());
        if (sample.HasError())
            return Result<void>::Failure(sample.ErrorValue());
        const auto &observed = sample.Value().worldFromReference;
        const auto expectedRotation = placement.rotation.TryNormalized();
        const auto observedRotation = observed.rotation.TryNormalized();
        if (expectedRotation.HasError() || observedRotation.HasError())
            return Result<void>::Failure(MakeError(XRErrors::PoseInvalid));
        const auto &a = expectedRotation.Value();
        const auto &b = observedRotation.Value();
        const Math::Vec4 expected{a.x, a.y, a.z, a.w};
        const Math::Vec4 actual{b.x, b.y, b.z, b.w};
        const float hemisphere = Math::Dot(expected, actual) < 0.0F ? -1.0F : 1.0F;
        // Allow fixed-point millimeter resolution and fp32 error in the native rigid inverse at large local offsets.
        const auto translationTolerance =
            std::max(0.001F, Math::Length(placement.translation) * 8.0F * std::numeric_limits<float>::epsilon());
        if (Math::LengthSquared(observed.translation - placement.translation) > translationTolerance * translationTolerance ||
            Math::LengthSquared(expected - actual * hemisphere) > 1.0e-8F)
            return Result<void>::Failure(
                MakeError(XRErrors::PoseInvalid, "Native reference relation disagrees with mounted World placement."));
        if (auto current = geometry->ValidateSource(); current.HasError())
            return current;
        mountedCalibration = sample.Value();
        return Result<void>::Success();
    }

    /** @copydoc OpenXRPlayHost::SceneState::Validate */
    Result<void> OpenXRPlayHost::SceneState::Validate(const OpenXRPlayHost &host) const {
        if (std::this_thread::get_id() != host.lane_ || host.pendingRevoke_ || host.pendingDetach_ || host.scene_.get() != this ||
            retiring || !geometry || !projection || !session.IsValid() || !host.input_.port ||
            host.sessions_->Snapshot().session != session || !host.input_.coordinator || !host.input_.coordinator->Current())
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        if (purpose == ScenePurpose::EditorPreview && !geometry->sourceScene.IsCurrent())
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        if (auto source = geometry->ValidateSource(); source.HasError())
            return source;
        if (geometry->mounted) {
            if (!mountedCalibration || mountedCalibration->reference != references.local || mountedCalibration->world != worldReference ||
                mountedCalibration->world.worldOriginRevision != host.input_.origin)
                return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        } else if (!host.input_.geometry) {
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        }
        return host.native_.Validate(session);
    }

    /** @copydoc OpenXRPlayHost::SceneState::Publish */
    void OpenXRPlayHost::SceneState::Publish(OpenXRPlayHost &host) noexcept {
        host.lastReferenceChange_.reset();
        published = true;
        host.input_.admitted = true;
        const auto decision = projection->plan.Decision(XRCapability::FixedFoveation);
        host.composition_.metrics.RecordFixedFoveationPlan(decision.state);
    }

    /** @copydoc OpenXRPlayHost::SceneState::Retire */
    void OpenXRPlayHost::SceneState::Retire(OpenXRPlayHost &host) noexcept {
        HORO_INVARIANT_MSG(std::this_thread::get_id() == host.lane_, "XR Scene retirement requires the owner lane");
        if (host.scene_.get() != this || retiring)
            return;  // Delayed outgoing Shutdown cannot revoke a replacement Scene.
        Editor::EditorVulkanXrViewportAccess::RevokeMirror(host.composition_.viewport);
        this->retiring = true;
        this->published = false;
        preparationCancellation.RequestCancellation();
        this->geometry->Revoke();
        host.RevokeSource();
    }

    /** @copydoc OpenXRPlayHost::SceneState::ProgressRetirement */
    Result<bool> OpenXRPlayHost::SceneState::ProgressRetirement(OpenXRPlayHost &host) {
        if (!host.scene_ || !host.scene_->retiring)
            return Result<bool>::Success(true);
        const auto candidate = host.scene_->session;
        if (!host.scene_->nativeRetired) {
            if (const auto resources = FrameState::RetireResources(host, candidate); resources.HasError() || !resources.Value())
                return resources;
            if (auto &writer = host.scene_->preparedWriter) {
                if (const auto closed = writer->Close(host.composition_.frontend); closed.HasError() || !closed.Value())
                    return closed;
                writer.reset();
            }
            if (auto &color = host.scene_->preparedColor) {
                if (const auto closed = color->owner.Close(); closed.HasError() || !closed.Value())
                    return closed;
                color.reset();
            }
            const auto retained = host.composition_.session.RetainedSession();
            if (auto retired =
                    retained ? host.composition_.session.RetireSession(candidate) : host.composition_.session.RetirePreparation();
                retired.HasError())
                return Result<bool>::Failure(retired.ErrorValue());
            host.scene_->nativeRetired = true;
        }
        if (auto finished = host.FinishFrameRetirement(candidate); finished.HasError())
            return Result<bool>::Failure(finished.ErrorValue());
        host.retired_ = candidate;  // Actual native/graph/image cleanup succeeded, never a request/Scene Shutdown receipt.
        if (host.scene_->activated) {
            auto canonical = RuntimeInternal::XRSessionHostControl::Retire(*host.sessions_, host.frames_, host, candidate);
            if (canonical.HasError())
                return Result<bool>::Failure(canonical.ErrorValue());
        }
        host.tracking_.Close(candidate);
        host.input_.coordinator.reset();
        host.input_.origin = {};
        if (host.scene_->purpose == ScenePurpose::Play)
            host.retiredScene_ = host.scene_->scene;
        host.scene_.reset();
        return Result<bool>::Success(true);
    }

}  // namespace Horo::Application::Internal
