/** @file OpenXRPlayFrameState.h
 * @brief Private candidate-owned native image and frame debt for the selected application host.
 */
#pragma once

#include "EditorVulkanXrViewportAccess.h"
#include "Horo/Runtime/Render/MultiviewMotionHistory.h"
#include "Horo/Runtime/Render/RenderFrontend.h"
#include "Horo/XR/XRMultiviewScene.h"
#include "OpenXRFrameCompositor.h"
#include "OpenXRPlayHost.h"
#include "OpenXRVulkanSwapchain.h"
#include "VulkanEditorGraphicsBridge.h"

namespace Horo::Application::Internal {
    /** @brief Physically owned pair of auxiliary swapchains, transferable from the private Scene to its frame owner. */
    struct OpenXRPlayHost::WriterPair final {
        struct Target final {
            XR::OpenXRInternal::OpenXRVulkanSwapchainImages images;
            XR::OpenXRInternal::OpenXRSwapchain owner;
            std::optional<XR::OpenXRInternal::NativeSwapchainAcquisition> acquisition;
            std::array<Render::RenderTextureViewHandle, 2> views{};

            Target(OpenXRPlayHost &host, XR::OpenXRInternal::OpenXRSelectedVulkanBinding &graphics,
                   const XrGraphicsBindingVulkanKHR &binding, Render::RenderQueueId queue,
                   Render::Detail::VulkanExternalViewDispatch dispatch);
        };

        Target motion;
        Target depth;
        std::optional<XR::OpenXRInternal::NativePreparedReprojectionProvider> preparedProvider;
        std::optional<XR::OpenXRInternal::NativeReprojectionProvider> provider;
        std::optional<XR::OpenXRInternal::OpenXRReprojectionFrameImages> coordinated;
        std::optional<XR::OpenXRInternal::NativeReprojectionFramePair> nativePair;
        XR::XRFrameId frame;
        std::optional<Editor::EditorVulkanXrViewportAccess::AuxiliaryImages> ready;
        bool nativeSubmitted{};
        bool available{};

        WriterPair(OpenXRPlayHost &host, XR::OpenXRInternal::OpenXRSelectedVulkanBinding &graphics,
                   const XrGraphicsBindingVulkanKHR &binding, const Render::Detail::VulkanEditorDevice &device,
                   Render::Detail::VulkanExternalViewDispatch views);

        /** @brief Stages both actual auxiliary allocations without issuing session/target ownership. */
        Result<void> Stage(const XR::OpenXRInternal::NativeSessionPreparation &session, const OpenXRProjectionWriter &plan,
                           PFN_xrGetInstanceProcAddr getProc);
        /** @brief Adopts the exact prepared allocations once into the issued session. */
        Result<void> Adopt(const XR::XRSessionId &session);
        /** @brief Creates the same allocations directly for a writer without a prepared reducer. */
        Result<void> Prepare(const XR::XRSessionId &session, const OpenXRProjectionWriter &plan, PFN_xrGetInstanceProcAddr getProc);
        /** @brief Acquires both images at zero timeout; an incomplete pair retains exact retirement debt. */
        Result<std::optional<Editor::EditorVulkanXrViewportAccess::AuxiliaryImages>> Acquire(Render::RenderFrontend &frontend,
                                                                                             const XR::XRFrameId &candidate,
                                                                                             const OpenXRProjectionWriter &plan);
        /** @brief Imports the canonical pair and creates only the frontend eye-view borrows. */
        Result<std::optional<Editor::EditorVulkanXrViewportAccess::AuxiliaryImages>> AcquireCoordinated(
            Render::RenderFrontend &frontend, const XR::XRFrameId &candidate, const XR::XRSwapchainImageId &projection);
        /** @brief Progresses omitted native debts without delaying an ordinary projection. */
        Result<void> PollOmitted(Render::RenderFrontend &frontend);
        /** @brief Returns the definitive loss from either of the exact paired allocations. */
        [[nodiscard]] XR::OpenXRInternal::NativeOwnerLoss RetainedOwnerLoss() const noexcept;
        /** @brief Retires all touched auxiliary images before the ordinary projection may finish. */
        Result<bool> Retire(Render::RenderFrontend &frontend);
        /** @brief Closes every native child; only a supplied lost session allows destructive lost retirement. */
        Result<bool> Close(Render::RenderFrontend &frontend, std::optional<XR::XRSessionId> lostSession = {});
    };

    struct OpenXRPlayHost::ColorPair final {
        XR::OpenXRInternal::OpenXRVulkanSwapchainImages images;
        XR::OpenXRInternal::OpenXRSwapchain owner;

        ColorPair(OpenXRPlayHost &host, XR::OpenXRInternal::OpenXRSelectedVulkanBinding &graphics,
                  const XrGraphicsBindingVulkanKHR &binding, const Render::Detail::VulkanEditorDevice &device,
                  Render::Detail::VulkanExternalViewDispatch viewDispatch)
            : images(host.composition_.frontend, graphics, binding, device.graphicsIdentity, viewDispatch),
              owner(host.native_, images, host.composition_.metrics.swapchain) {}
    };

    /** @brief Candidate-owned physical image/compositor children of the SAME selected native and render owners.
     * @details Native failures keep this storage retained by the App. Scene Shutdown may revoke its typed
     * publication, but cannot drop these children, outgoing native dependencies or queued image leases.
     * No Scene/component/Input borrow is retained here; all such handoffs are owned typed values.
     */
    struct OpenXRPlayHost::FrameState final : XR::OpenXRInternal::IOpenXRCompositionSpace {
        OpenXRPlayHost &host;
        const XR::XRSessionId session;
        std::shared_ptr<ColorPair> colorStorage;
        XR::OpenXRInternal::OpenXRVulkanSwapchainImages &images;
        XR::OpenXRInternal::OpenXRSwapchain &color;
        XR::OpenXRInternal::OpenXRFrameCompositor compositor;
        XR::OpenXRInternal::NativeProjectionResolution resolution;

        std::shared_ptr<WriterPair> writer;
        Render::RenderTextureDescriptor allocation;
        std::optional<XR::OpenXRInternal::NativeSwapchainAcquisition> acquisition;
        std::array<Render::RenderTextureViewHandle, MaximumProjectionViews> eyeViews{};
        std::optional<XR::XRViewRenderPlan> plan;

        /** @brief Exact renderer alpha intent and installed World mapping for the bound native prediction. */
        struct PassthroughFrame final {
            XR::XRPassthroughScope scope;
            Render::MultiviewPublication publication;
            XR::XRPoseSample referenceToWorld;
        };

        std::optional<PassthroughFrame> passthrough;

        /** @brief Pins the exact workspace review and tracked Edit scope used by a bound ghost frame. */
        struct EditorReviewFrame final {
            std::uint64_t review;
            CancellationToken lifetime;
            CancellationToken trackedScope;
        };

        std::optional<EditorReviewFrame> editorReview;
        std::optional<Render::MultiviewMotionFrame> motionFrame;
        std::optional<XR::XRLightEstimateScope> nativeLightingScope; /**< Exact authorization for pixels in this projection. */
        std::optional<XR::XRFrameId> coverageFrame;
        OpenXRPlayCoverageStatus coverageStatus{OpenXRPlayCoverageStatus::Unobserved};
        std::optional<Editor::EditorVulkanXrViewportAccess::CoverageReduction> reduction;
        std::optional<XR::XRObservedReprojectionHistory> synthesisHistory;
        std::optional<XR::OpenXRInternal::NativePresentationViews> views;
        std::optional<XR::OpenXRInternal::NativePresentationViews> lastProjectedViews;

        struct GazeProfileEvidence {
            XR::XRRuntimeTime sample;
            XR::XRTrackingSnapshotRevision cutoff;
            [[nodiscard]] bool operator==(const GazeProfileEvidence &) const noexcept = default;
        };

        struct RenderingGazeSample {
            XR::XRPoseSample pose;
            GazeProfileEvidence evidence;
        };

        std::optional<GazeProfileEvidence> gazeProfile;
        bool gazeProfileUnsupported{};

        [[nodiscard]] const XR::XRTrackingSnapshot *GazeCutoff() const noexcept;
        [[nodiscard]] std::optional<RenderingGazeSample> RenderingGaze() const;
        [[nodiscard]] bool GazeProfileCurrent() const;
        [[nodiscard]] Result<void> RestoreFixedGazeProfile();
        [[nodiscard]] Result<void> UpdateGazeProfile();
        /** @brief Checks whether this frame still presents its exact live review, or carries only committed draws. */
        [[nodiscard]] bool EditorReviewCurrent() const noexcept;

        /** @brief Exact Scene and coordinate basis retaining the submitted draw resources. */
        struct CanvasOcclusionOwner final {
            std::weak_ptr<SceneState> scene;
            XR::XRCoordinateSpace world;
        };

        Editor::XrSceneDetail::CanvasOcclusionFrames canvasOcclusion;
        CanvasOcclusionOwner pendingCanvasOcclusionOwner;
        CanvasOcclusionOwner presentedCanvasOcclusionOwner;
        std::optional<Editor::EditorVulkanXrViewportAccess::ProjectionSubmission> encoded;
        std::uint64_t hostFrameNumber{}; /**< Exact successful bind receipt, not another frame issuer. */
        bool canvasBound{};
        bool guiFinished{};
        bool acquisitionRecorded{};
        bool rendered{};
        bool clockBound{};
        bool completionTimingObserved{};
        bool vignetteBound{};

        FrameState(OpenXRPlayHost &owner, const XR::XRSessionId &candidate, std::shared_ptr<ColorPair> storage,
                   const Render::RenderTextureDescriptor &descriptor)
            : host(owner), session(candidate), colorStorage(std::move(storage)), images(colorStorage->images), color(colorStorage->owner),
              compositor(owner.native_, owner.frames_, *this), allocation(descriptor) {}

        /** @brief Preserves the original frame failure while retaining any failed canonical abort debt. */
        Result<bool> Fail(const Error &error) {
            const auto aborted = host.AbortRenderFrame();
            (void)aborted;
            return Result<bool>::Failure(error);
        }

        /** @brief Refreshes gaze for a new prediction and closes non-renderable waits with the same zero-layer protocol. */
        Result<bool> StartPrediction() {
            using Output = Result<bool>;
            coverageFrame.reset();
            if (const auto profile = UpdateGazeProfile(); profile.HasError())
                return Output::Failure(profile.ErrorValue());
            auto state = host.frames_.Snapshot();
            if (writer && writer->frame.IsValid())
                return Output::Failure(MakeError(XR::XRErrors::OperationIncompatible));
            if (!host.sessions_->Snapshot().admitsFrames)
                return Output::Success(false);  // Real native Ready/Running events, never Scene publication, admit waits.
            rendered = false;
            completionTimingObserved = false;
            vignetteBound = false;
            encoded.reset();
            acquisitionRecorded = false;
            guiFinished = false;
            views.reset();
            plan.reset();
            passthrough.reset();
            editorReview.reset();
            motionFrame.reset();
            nativeLightingScope.reset();
            reduction.reset();
            synthesisHistory.reset();
            const auto waited = compositor.Wait();
            if (waited.HasError())
                return Output::Failure(waited.ErrorValue());
            if (!waited.Value().frame.IsValid())
                return Output::Failure(MakeError(XR::XRErrors::OperationUnavailable));
            if (auto begun = compositor.Begin(waited.Value().frame); begun.HasError())
                return Output::Failure(begun.ErrorValue());
            state = host.frames_.Snapshot();
            if (waited.Value().status != XR::XRFrameStatus::Ok || !state.renderAdmitted) {
                guiFinished = true;
                if (state.renderAdmitted) {
                    if (auto aborted = host.AbortRenderFrame(); aborted.HasError())
                        return Output::Failure(aborted.ErrorValue());
                }
                if (auto ended = compositor.EndEmpty(state.frame); ended.HasError())
                    return Output::Failure(ended.ErrorValue());
                CompleteMotion(false);
                return Output::Success(false);
            }
            return Output::Success(true);
        }

        /** @brief Observes the actual converted deadline and retires missed predictions without another camera or wait. */
        Result<bool> CheckDeadline() {
            using Output = Result<bool>;
            const auto state = host.frames_.Snapshot();
            const auto pacing = ObservePacing(state.frame);
            if (pacing.HasError()) {
                host.composition_.metrics.RecordCpuDeadline(std::nullopt);
                return Fail(pacing.ErrorValue());
            }
            if (const auto deadline = pacing.Value().deadline; deadline != XR::OpenXRInternal::NativeFrameDeadline::WithinBudget) {
                host.composition_.metrics.RecordCpuDeadline(deadline);
                if (auto aborted = host.AbortRenderFrame(); aborted.HasError())
                    return Output::Failure(aborted.ErrorValue());
                if (auto tail = host.ProgressTail(); tail.HasError())
                    return Output::Failure(tail.ErrorValue());
                return Output::Success(false);  // Actual missed prediction: finish zero-layer debt, never wait or render another camera.
            }
            return Output::Success(true);
        }

        /** @brief Resolves presentation time against this exact retained frame. */
        [[nodiscard]] Result<XR::OpenXRInternal::NativeFramePacingObservation> ObservePacing(const XR::XRFrameId &frame) const {
            const auto now = host.clock_.PresentationNow();
            if (now.HasError())
                return Result<XR::OpenXRInternal::NativeFramePacingObservation>::Failure(now.ErrorValue());
            return compositor.ObservePacing(frame, now.Value());
        }

        /** @brief Requires tracked eye and reference components for Edit planning and custom gaze rendering. */
        [[nodiscard]] static bool HasTrackedPresentationViews(const XR::OpenXRInternal::NativePresentationViews &observed) noexcept {
            constexpr XrViewStateFlags tracked = XR_VIEW_STATE_POSITION_TRACKED_BIT | XR_VIEW_STATE_ORIENTATION_TRACKED_BIT;
            const auto &components = observed.referenceToWorld.components;
            return (observed.flags & tracked) == tracked && components.positionMeters.validity == XR::XRPoseComponentValidity::Tracked &&
                   components.orientation.validity == XR::XRPoseComponentValidity::Tracked &&
                   components.loss == XR::XRTrackingLossState::None;
        }

        /** @brief Captures the late presentation-only views for the exact begun prediction. */
        Result<void> LocatePresentationViews() {
            const auto state = host.frames_.Snapshot();
            const auto time = host.clock_.PresentationTime(state.predictedDisplayTime);
            if (time.HasError())
                return Result<void>::Failure(time.ErrorValue());
            auto observedViews = host.composition_.session.LocatePresentation(session, time.Value());
            if (observedViews.HasError()) {
                lastProjectedViews.reset();
                host.WithdrawEditorPreviewEvidence();
                return Result<void>::Failure(observedViews.ErrorValue());
            }
            const auto &observed = observedViews.Value();
            if (!HasTrackedPresentationViews(observed)) {
                lastProjectedViews.reset();
                if (host.OwnsEditorPreview())
                    host.WithdrawEditorPreviewEvidence();
            }
            if (host.frames_.LocateViews(state.frame, observed.count) != XR::XRFrameStatus::Ok)
                return Result<void>::Failure(MakeError(XR::XRErrors::OperationIncompatible));
            views.emplace(std::move(observedViews).Value());
            return Result<void>::Success();
        }

        /** @brief Acquires and retains the next native borrow without claiming render completion. */
        static Result<bool> WaitAndImport(XR::OpenXRInternal::OpenXRSwapchain &owner,
                                          std::optional<XR::OpenXRInternal::NativeSwapchainAcquisition> &image);
        /** @brief Retains every successfully created eye view for retryable retirement. */
        static Result<void> PrepareEyeViews(Render::RenderFrontend &frontend, const XR::OpenXRInternal::NativeSwapchainAcquisition &image,
                                            const Render::RenderTextureDescriptor &descriptor, Render::RenderTextureAspect aspect,
                                            std::span<Render::RenderTextureViewHandle> views);
        /** @brief Releases the caller's view handles while retaining canonical queue pins. */
        static Result<void> ReleaseEyeViews(Render::RenderFrontend &frontend, std::span<Render::RenderTextureViewHandle> views);
        /** @brief Zero-time observes native wait/queue retirement before releasing the exact allocation. */
        static Result<bool> RetireImage(Render::RenderFrontend &frontend, XR::OpenXRInternal::OpenXRSwapchain &owner,
                                        std::span<Render::RenderTextureViewHandle> views);

        /** @brief Prepares one image and locates its presentation views after the last potentially deferred step. */
        Result<bool> PrepareProjectionInputs() {
            using Output = Result<bool>;
            const auto state = host.frames_.Snapshot();
            if (acquisitionRecorded)
                return Output::Success(true);
            if (state.phase != XR::XRFramePhase::Begun || !state.renderAdmitted)
                return Output::Failure(MakeError(XR::XRErrors::OperationIncompatible));
            const auto imported = WaitAndImport(color, acquisition);
            if (imported.HasError() || !imported.Value())
                return imported;
            const auto activeViews = std::span{eyeViews}.first(allocation.layerCount);
            if (auto ready =
                    PrepareEyeViews(host.composition_.frontend, *acquisition, allocation, Render::RenderTextureAspect::Color, activeViews);
                ready.HasError())
                return Output::Failure(ready.ErrorValue());
            // Keep the sole native view locate beside render binding, after the zero-time image retry path.
            if (const auto located = LocatePresentationViews(); located.HasError())
                return Output::Failure(located.ErrorValue());
            if (host.frames_.Acquire(state.frame, acquisition->image) != XR::XRFrameStatus::Ok)
                return Output::Failure(MakeError(XR::XRErrors::OperationIncompatible));
            acquisitionRecorded = true;
            return Output::Success(true);
        }

        /** @brief Checks the located relation against the exact bound native references and frame prediction. */
        Result<XR::XRPoseSample> ReferencePose(const SceneState &scene, const XR::XRFrameSnapshot &frame,
                                               const XR::XRWorldOriginRevision origin) const {
            const auto &reference = views->referenceToWorld;
            const bool selectedBase =
                reference.source == scene.references.local || (scene.references.stage && reference.source == *scene.references.stage);
            if (session != frame.frame.session || session != scene.references.session || reference.source != views->reference ||
                !selectedBase || reference.target != scene.worldReference ||
                reference.time.renderPrediction != frame.predictedDisplayTime ||
                reference.purpose != XR::XRPosePurpose::PresentationPrediction)
                return Result<XR::XRPoseSample>::Failure(MakeError(XR::XRErrors::IdentityStale));
            return XR::XRPoseSample::Create(reference, session, origin);
        }

        /** @brief Applies the Scene's committed Character placement to the validated eye relation. */
        Result<XR::XRPoseSample> GameplayReferencePose(const SceneState &scene, const XR::XRPoseSample &nativeReference) const {
            if (scene.locomotion && scene.locomotion->worldPlacement)
                return XR::PlaceXRWorldPose(views->referenceToWorld, *scene.locomotion->worldPlacement);
            return Result<XR::XRPoseSample>::Success(nativeReference);
        }

        /** @brief Converts the validated same-frame view plan and calibrated reference into the existing scene contract. */
        Result<XR::XRMultiviewScene> ConvertScene(const XR::XRViewRenderPlan &viewPlan, const XR::XRViewConfigurationId &configuration,
                                                  XR::XRViewConfigurationRevision revision, XR::XRWorldOriginRevision origin,
                                                  const XR::XRPoseSample &reference,
                                                  const Render::MultiviewPublication &publication) const {
            const auto &support = host.composition_.frontend.Capabilities().support;
            const std::array acquiredImages{acquisition->image};
            const std::array references{reference, reference, reference, reference};
            const auto viewCount = static_cast<std::uint32_t>(viewPlan.Views().size());
            constexpr auto maximumInstances = Render::MultiviewExtractionLimits::HardMaximumInstances;
            const Render::MultiviewExtractionLimits limits{.maximumViews = viewCount,
                                                           .maximumCullTests = maximumInstances * viewCount,
                                                           .maximumExpandedDraws = maximumInstances * viewCount};
            const XR::XRMultiviewOwnerState
                owner{session, configuration, revision, origin, acquiredImages, publication, Render::ResolveMultiviewCapabilities(support)};
            return XR::XRMultiviewScene::Create({viewPlan,
                                                 std::span{references}.first(viewCount),
                                                 {},
                                                 publication,
                                                 Math::ClipDepthRange::ZeroToOne,
                                                 ProjectionDepth.nearMeters,
                                                 ProjectionDepth.farMeters,
                                                 Render::MultiviewExecutionPolicy::Multipass,
                                                 limits},
                                                owner);
        }

        /** @brief Polls eye/GUI reference retirement before physical release, without issuing logical frame completion.
         * @pre The same canonical tail has accepted GUI completion or explicit scene retirement; no normal-frame wait.
         */
        Result<bool> RetireImageReferences() {
            if (writer) {
                const auto retired = writer->Retire(host.composition_.frontend);
                if (retired.HasError() || !retired.Value())
                    return retired;
            }
            return RetireImage(host.composition_.frontend, color, eyeViews);
        }

        Result<XrSpace> Borrow(const XR::XRCoordinateSpace &space) const override {
            return host.composition_.session.BorrowPresentationReference(space);
        }

        /** @brief Ends a fully released projection, adding the underlay only for the exact live alpha proof. */
        [[nodiscard]] Result<void> EndRenderedProjection(const XR::XRFrameId &frame);

        /** @brief Converts the same encoded projection into a canonical submission only after native queue acceptance. */
        [[nodiscard]] Result<bool> AdmitRecordedProjection(const XR::XRFrameId &frame);

        /** @brief Registers the actual current pair only with complete same-signal coverage and committed history. */
        [[nodiscard]] bool SubmitSynthesis(const XR::XRFrameId &frame, std::span<const XR::XRSwapchainImageId> projection);

        /** @brief Compiles exact released subimages and renderer counts into one native End. */
        [[nodiscard]] Result<void> EndSynthesis(const XR::XRFrameId &frame,
                                                std::span<const XR::OpenXRInternal::NativeProjectionTarget> projection);

        /** @brief Consumes exact queue-observed coverage before this frame's paired writer releases its image references. */
        void ObserveCoverage(const XR::XRFrameId &frame) noexcept;
        /** @brief Samples time once after Poll proves the exact queue-accepted projection completed. */
        void ObserveRenderCompletion(const XR::XRFrameId &frame);

        /** @brief Reports the exact compositor result to the existing selected viewport after successful native end. */
        void CompleteMotion(bool projected) noexcept;

        /** @brief Retires only the exact candidate's frame/image/queue children through the same host.
         * @param host Same retained owner. @param candidate Exact retained Scene candidate.
         * @return False while actual debt remains, original failure, or complete resource retirement.
         */
        [[nodiscard]] static Result<bool> RetireResources(OpenXRPlayHost &host, const XR::XRSessionId &candidate);
        /** @brief Retires graphics after native stopping or the exact captured Lost state permits recovery. */
        [[nodiscard]] static Result<bool> RetireGraphics(OpenXRPlayHost &host, bool lost);
        /** @brief Polls the same submitted queue debt and releases exact eye views during explicit Lost recovery.
         * @return False while recording remains open, original poll/release error or successful view revocation.
         */
        [[nodiscard]] Result<bool> RetireViewsAfterLoss();

        static constexpr XR::OpenXRInternal::NativeProjectionDepth ProjectionDepth{};
    };

}  // namespace Horo::Application::Internal
