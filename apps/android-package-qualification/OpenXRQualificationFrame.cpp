#include "OpenXRQualificationFrame.h"

#include "Horo/XR/XRErrors.h"
#include "OpenXRVulkanSwapchain.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace Horo::AndroidQualification {
    using namespace Render;
    using namespace XR;
    using namespace XR::OpenXRInternal;

    namespace {
        constexpr std::uint32_t StereoViews{2};
        constexpr std::uint32_t MaximumFrameAttempts{32};
        constexpr auto FrameOpportunityBudget = std::chrono::seconds{15};

        /** @brief Validates the official event/frame dispatch before treating it as prepared capability evidence. */
        Result<void> ValidateProtocol(const NativeDiscoveryBorrow &owner) {
            constexpr std::array names{"xrWaitFrame",    "xrBeginFrame", "xrEndFrame",           "xrPollEvent",
                                       "xrBeginSession", "xrEndSession", "xrRequestExitSession", "xrLocateViews"};
            for (const char *name : names) {
                PFN_xrVoidFunction function{};
                if (owner.getProc(owner.instance, name, &function) != XR_SUCCESS || !function)
                    return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));
            }
            return Result<void>::Success();
        }

        /** @brief Maps native validated camera values to the canonical Local projection plan. */
        XRViewDescriptor ProjectionView(const NativeProjectionViews &views, std::uint32_t eye, const XRTimeEvidence &time,
                                        FramebufferExtent recommended, FramebufferExtent maximum) {
            const auto &native = views.views[eye];
            const auto &source = views.eyes[eye];
            const bool positionTracked = (views.flags & XR_VIEW_STATE_POSITION_TRACKED_BIT) != 0;
            const bool orientationTracked = (views.flags & XR_VIEW_STATE_ORIENTATION_TRACKED_BIT) != 0;
            return {.id = {source.id.session, {eye, source.id.slot.generation}},
                    .order = eye,
                    .role = eye == 0 ? XRViewRole::PrimaryLeft : XRViewRole::PrimaryRight,
                    .pose = {source.id.session,
                             source,
                             views.reference,
                             XRPosePurpose::PresentationPrediction,
                             time,
                             {.positionMeters = {{Math::Vec3{native.pose.position.x, native.pose.position.y, native.pose.position.z}},
                                                 positionTracked ? XRPoseComponentValidity::Tracked : XRPoseComponentValidity::Inferred},
                              .orientation = {{Math::Quaternion{native.pose.orientation.x, native.pose.orientation.y,
                                                                native.pose.orientation.z, native.pose.orientation.w}},
                                              orientationTracked ? XRPoseComponentValidity::Tracked : XRPoseComponentValidity::Inferred},
                              .confidence = positionTracked && orientationTracked ? XRTrackingConfidence::High : XRTrackingConfidence::Low,
                              .loss = XRTrackingLossState::None}},
                    .projection = {std::tan(native.fov.angleLeft), std::tan(native.fov.angleRight), std::tan(native.fov.angleDown),
                                   std::tan(native.fov.angleUp)},
                    .recommendedExtent = recommended,
                    .maximumExtent = maximum};
        }
    }  // namespace

    /** @brief Routes only the actual RuntimeHost dispatch into the qualification Input owner. */
    class OpenXRQualificationFrame::CutoffDriver final : public Runtime::RuntimeLifecycleParticipant {
    public:
        explicit CutoffDriver(OpenXRQualificationFrame &owner) noexcept : owner_(owner) {}

        Result<void> Startup(const CancellationToken &) override {
            return Result<void>::Success();
        }

        Result<void> OnPhase(Runtime::RuntimePhase phase, const Runtime::FrameContext &context) override {
            return phase == Runtime::RuntimePhase::BuildInputSnapshot ? owner_.BuildInputCutoff(context) : Result<void>::Success();
        }

        Result<void> OnFixedUpdate(const Runtime::FixedStepContext &) override {
            return Result<void>::Success();
        }

        void Shutdown() noexcept override {}

    private:
        OpenXRQualificationFrame &owner_;
    };

    /** @copydoc OpenXRQualificationClear::OpenXRQualificationClear */
    OpenXRQualificationClear::OpenXRQualificationClear(RenderFrontend &renderer, FramebufferExtent extent, RenderGraphResourceId slot,
                                                       RenderGraphPassRef pass, Detail::PreparedRenderGraphTemplate topology,
                                                       std::uint64_t deviceIncarnation) noexcept
        : renderer_(&renderer), extent_(extent), slot_(slot), pass_(pass), topology_(std::move(topology)),
          deviceIncarnation_(deviceIncarnation) {}

    /** @copydoc OpenXRQualificationClear::Prepare */
    Result<OpenXRQualificationClear> OpenXRQualificationClear::Prepare(RenderFrontend &renderer,
                                                                       const Detail::RenderExternalTextureFacts &color) {
        using Outcome = Result<OpenXRQualificationClear>;
        if (color.descriptor.layerCount != StereoViews || color.deviceIncarnation != renderer.Capabilities().support.deviceIncarnation)
            return Outcome::Failure(MakeError(XRErrors::ExternalTargetInvalid));
        auto created = RenderGraphBuilder::Create({.maxPasses = 1, .maxResources = 1, .maxUsages = 1, .maxDependencies = 1});
        if (created.HasError())
            return Outcome::Failure(created.ErrorValue());
        auto builder = std::move(created).Value();
        const auto pass = builder.AddPass(RenderPassKind::Graphics, RenderQueueRole::Graphics);
        if (pass.HasError())
            return Outcome::Failure(pass.ErrorValue());
        const auto slot = Detail::PreparedRenderGraphTemplate::DeclareTexture(builder, color.descriptor, color.acquired,
                                                                              color.requiredFinal, color.deviceIncarnation);
        if (slot.HasError())
            return Outcome::Failure(slot.ErrorValue());
        const auto target = slot.Value().resource;
        if (const auto added = builder.AddUsage({pass.Value(), target, RenderGraphAccess::Write, RenderGraphUsageKind::ColorAttachment});
            added.HasError())
            return Outcome::Failure(added.ErrorValue());
        auto graph = builder.Finalize();
        if (graph.HasError())
            return Outcome::Failure(graph.ErrorValue());
        const std::array queues{RenderQueueAssignment{RenderQueueRole::Graphics, color.acquired.queue}};
        const std::array slots{slot.Value()};
        auto topology = Detail::PreparedRenderGraphTemplate::Prepare(std::move(graph).Value(), slots, {}, queues, 1);
        if (topology.HasError())
            return Outcome::Failure(topology.ErrorValue());
        return Outcome::Success(
            {renderer, color.descriptor.extent, target, pass.Value(), std::move(topology).Value(), color.deviceIncarnation});
    }

    /** @copydoc OpenXRQualificationClear::Submit */
    Result<RenderCpuWait> OpenXRQualificationClear::Submit(std::uint64_t frame, RenderTextureHandle texture) {
        using Outcome = Result<RenderCpuWait>;
        const std::array bindings{Detail::RenderGraphExternalTextureBinding{slot_, texture}};
        const auto graph = topology_.Bind(*renderer_, 0, bindings);
        if (graph.HasError())
            return Outcome::Failure(graph.ErrorValue());
        auto opened = renderer_->BeginFrame({frame, extent_});
        if (opened.HasError())
            return Outcome::Failure(opened.ErrorValue());
        auto rendererFrame = std::move(opened).Value();
        auto reserved = rendererFrame.ReserveSubmission(RenderQueueRole::Graphics);
        if (reserved.HasError())
            return Outcome::Failure(reserved.ErrorValue());
        const std::array workload{RenderGraphPassWorkload{pass_, RenderGraphColorAttachment{slot_, {}}}};
        const std::array submission{RenderGraphQueueSubmission{reserved.Value(), {0, 1}}};
        const auto cleared = rendererFrame.ExecuteSubmittedGraph(*graph.Value(), workload, submission);
        if (cleared.HasError())
            return Outcome::Failure(cleared.ErrorValue());
        const auto submitted = rendererFrame.Present();
        if (submitted.HasError())
            return Outcome::Failure(submitted.ErrorValue());
        return Outcome::Success({.completion = reserved.Value().signal, .expectedDeviceIncarnation = deviceIncarnation_});
    }

    /** @copydoc OpenXRQualificationFrame::OpenXRQualificationFrame */
    OpenXRQualificationFrame::OpenXRQualificationFrame(OpenXRNativeSession &native, OpenXRSwapchain &swapchain,
                                                       const OpenXRVulkanSwapchainImages &images, OpenXRQualificationInput &input,
                                                       RenderFrontend &renderer, const XRLoaderPreflightSnapshot &preflight,
                                                       NativeOpenXRDispatch dispatch)
        : native_(native), swapchain_(swapchain), images_(images), input_(input), renderer_(renderer), preflight_(preflight),
          dispatch_(dispatch) {}

    /** @copydoc OpenXRQualificationFrame::Start */
    Result<void> OpenXRQualificationFrame::Start(const NativeSystemCensus &system, const NativeSessionCensus &session) {
        using Outcome = Result<void>;
        const auto discovery = native_.BorrowDiscovery(preflight_.Attempt());
        if (discovery.HasError())
            return Outcome::Failure(discovery.ErrorValue());
        if (auto protocol = ValidateProtocol(discovery.Value()); protocol.HasError())
            return protocol;
        const auto clock = native_.ReadExtensionAdmission(preflight_.Attempt(), OpenXRPlatformTimeRoute().extension);
        if (clock.HasError())
            return Outcome::Failure(clock.ErrorValue());
        if (clock.Value().state != NativeExtensionState::Enabled || system.primaryViewCount != StereoViews ||
            swapchain_.Phase() != NativeSwapchainPhase::Prepared)
            return Outcome::Failure(MakeError(XRErrors::OperationUnsupported));

        const auto color = images_.PreparedColorFacts();
        if (color.HasError())
            return Outcome::Failure(color.ErrorValue());
        auto clear = OpenXRQualificationClear::Prepare(renderer_, color.Value());
        if (clear.HasError())
            return Outcome::Failure(clear.ErrorValue());
        texture_ = color.Value().descriptor;
        clear_.emplace(std::move(clear).Value());

        const auto selectedSystem = native_.PreparedSystem({preflight_, preflight_.Attempt()});
        if (selectedSystem.HasError())
            return Outcome::Failure(selectedSystem.ErrorValue());
        const auto spaces = std::span{session.spaces}.first(session.spaceCount);
        const auto blend = std::span{system.primaryBlendModes}.first(system.primaryBlendModeCount);
        XRCapabilityDescriptor descriptor{.system = selectedSystem.Value(),
                                          .revision = XRCapabilityRevision::Create(1).Value(),
                                          .limits = {.maximumViews = StereoViews,
                                                     .maximumSpaces = 8,
                                                     .maximumActions = 4,
                                                     .maximumDevices = 2}};
        const auto admit = [&](XRCapability capability, bool available) {
            descriptor.states[static_cast<std::size_t>(capability)] =
                available ? XRCapabilityState::Available : XRCapabilityState::Unsupported;
        };
        admit(XRCapability::PrimaryOpaqueStereo, std::ranges::find(blend, XR_ENVIRONMENT_BLEND_MODE_OPAQUE) != blend.end());
        admit(XRCapability::OrientationTracking, system.system.trackingProperties.orientationTracking == XR_TRUE);
        admit(XRCapability::PositionTracking, system.system.trackingProperties.positionTracking == XR_TRUE);
        admit(XRCapability::LocalSpace, std::ranges::find(spaces, XR_REFERENCE_SPACE_TYPE_LOCAL) != spaces.end());
        admit(XRCapability::ViewSpace, std::ranges::find(spaces, XR_REFERENCE_SPACE_TYPE_VIEW) != spaces.end());
        // The caller has already prepared the exact color target and all authored action/Input routes.
        for (const auto capability : {XRCapability::Projection, XRCapability::PredictedFrames, XRCapability::SessionLossLifecycle,
                                      XRCapability::ExternalColorTargets, XRCapability::BooleanActions, XRCapability::FloatActions,
                                      XRCapability::Vector2Actions, XRCapability::PoseActions, XRCapability::CanonicalInputProjection})
            admit(capability, true);
        for (std::size_t index = 0; index < StereoViews; ++index) {
            const auto &view = system.primaryViews[index];
            recommended_[index] = {view.recommendedImageRectWidth, view.recommendedImageRectHeight};
            maximum_[index] = {view.maxImageRectWidth, view.maxImageRectHeight};
        }
        auto published = XRCapabilitySnapshot::Create(descriptor);
        if (published.HasError())
            return Outcome::Failure(published.ErrorValue());
        capabilities_.emplace(std::move(published).Value());
        const auto planned = NegotiateXRFeatures(*capabilities_, descriptor.system, descriptor.revision,
                                                 {.profile = XRFeatureProfile::Projection1_0, .requestedLimits = descriptor.limits});
        if (!planned.plan)
            return Outcome::Failure(MakeError(XRErrors::OperationUnsupported));
        const auto activated = sessions_.Activate(*capabilities_, descriptor.system, descriptor.revision, *planned.plan);
        if (activated.HasError())
            return Outcome::Failure(activated.ErrorValue());
        if (frames_.BindConfiguration({activated.Value(), {1, 1}}, *capabilities_, {StereoViews, 1, 1}) != XRFrameStatus::Ok)
            return Outcome::Failure(MakeError(XRErrors::ViewPlanInvalid));
        const std::array swapchains{&swapchain_};
        if (auto events = events_.Bind(dispatch_, swapchains); events.HasError())
            return events;
        eventBound_ = true;
        deadline_ = std::chrono::steady_clock::now() + FrameOpportunityBudget;
        if (const auto compositor = compositor_.Bind(dispatch_, {}); compositor.HasError())
            return compositor;
        return StartInputHost();
    }

    /** @copydoc OpenXRQualificationFrame::Validate */
    Result<void> OpenXRQualificationFrame::Validate(const XRSessionId &session, const XRLoaderPreflightSnapshot &preflight,
                                                    const XRFeaturePlan &plan) const {
        if (!session_.IsValid() || session != session_ || preflight.Attempt() != preflight_.Attempt() || !capabilities_ ||
            plan.Profile() != XRFeatureProfile::Projection1_0 ||
            ValidateXRFeaturePlan(plan, *capabilities_, capabilities_->System(), capabilities_->Revision()) !=
                XRFeatureNegotiationStatus::Ok)
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        return Result<void>::Success();
    }

    /** @copydoc XR::IXRSessionResources::Prepare */
    Result<void> OpenXRQualificationFrame::Prepare(XRSessionPreparation stage, const XRSessionId &session, const XRFeaturePlan &plan) {
        using Outcome = Result<void>;
        if (stage == XRSessionPreparation::NativeSessionAndSwapchains) {
            session_ = session;
            if (auto active = native_.Activate({.candidate = session,
                                                .preflight = preflight_,
                                                .capabilities = *capabilities_,
                                                .plan = plan,
                                                .activeAttempt = preflight_.Attempt(),
                                                .productMode = preflight_.ProductMode()});
                active.HasError())
                return active;
            return swapchain_.AdoptColorProjection({session, {1, 1}});
        }
        if (stage == XRSessionPreparation::InputAndUi) {
            if (auto bound = input_.Bind(session, sessions_, plan, dispatch_); bound.HasError())
                return bound;
            const auto clock = native_.RegisterFeatureProvider(session, OpenXRPlatformTimeRoute());
            if (clock.HasError())
                return Outcome::Failure(clock.ErrorValue());
            clock_ = clock.Value();
        }
        return Outcome::Success();
    }

    /** @copydoc OpenXRQualificationFrame::StartInputHost */
    Result<void> OpenXRQualificationFrame::StartInputHost() {
        auto host = Runtime::RuntimeHost::Create(inputClock_);
        if (host.HasError())
            return Result<void>::Failure(host.ErrorValue());
        inputHost_ = std::move(host).Value();
        inputDispatch_ = inputHost_->DispatchSource();
        if (auto added = inputHost_->AddParticipant(std::make_unique<CutoffDriver>(*this)); added.HasError())
            return added;
        return inputHost_->Startup();
    }

    /** @copydoc OpenXRQualificationFrame::SampleInputTime */
    Result<XRTimeEvidence> OpenXRQualificationFrame::SampleInputTime(const Runtime::FrameContext &context) const {
        using Outcome = Result<XRTimeEvidence>;
        Runtime::RuntimeDispatchFacts facts;
        constexpr auto step = Runtime::FrameSchedulerConfig{}.fixedStep;
        const auto quantum = step.ToNanoseconds();
        if (context.dispatchEvidence.Read(inputDispatch_, Runtime::RuntimePhase::BuildInputSnapshot, facts) !=
            Runtime::RuntimeDispatchStatus::Valid)
            return Outcome::Failure(MakeError(XRErrors::TimeDomainIncompatible));
        if ((facts.committedTick && facts.committedDuration != step) ||
            facts.committedTick > static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)() / quantum))
            return Outcome::Failure(MakeError(XRErrors::CapacityExceeded));
        const auto simulation = XRSimulationTime::Create(static_cast<std::int64_t>(facts.committedTick) * quantum);
        if (simulation.HasError())
            return Outcome::Failure(simulation.ErrorValue());
        const auto provider = native_.BorrowFeatureProvider(*clock_);
        if (provider.HasError())
            return Outcome::Failure(provider.ErrorValue());
        const auto sample = SampleOpenXRPlatformTime(provider.Value().native.instance, provider.Value().function);
        if (sample.HasError())
            return Outcome::Failure(sample.ErrorValue());
        if (const auto current = native_.BorrowFeatureProvider(*clock_); current.HasError())
            return Outcome::Failure(current.ErrorValue());
        Runtime::RuntimeDispatchFacts current;
        if (context.dispatchEvidence.Read(inputDispatch_, Runtime::RuntimePhase::BuildInputSnapshot, current) !=
                Runtime::RuntimeDispatchStatus::Valid ||
            current.frame != facts.frame || current.committedTick != facts.committedTick ||
            current.committedAttempt != facts.committedAttempt)
            return Outcome::Failure(MakeError(XRErrors::IdentityStale));
        return Outcome::Success({sample.Value(), simulation.Value(), {}});
    }

    /** @copydoc OpenXRQualificationFrame::BuildInputCutoff */
    Result<void> OpenXRQualificationFrame::BuildInputCutoff(const Runtime::FrameContext &context) {
        if (!rawCutoff_)
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        const bool admitted = !inputInterrupted_ && rawCutoff_->window.focused && sessions_.Admit(session_, true).HasValue();
        return input_.CommitCutoff(*rawCutoff_, admitted ? std::optional{SampleInputTime(context)} : std::nullopt);
    }

    /** @copydoc OpenXRQualificationFrame::PumpInput */
    void OpenXRQualificationFrame::PumpInput(const Input::RawInputSnapshot &raw, bool interrupted) {
        if (rawCutoff_)
            return;
        if (!inputHost_) {
            static_cast<void>(input_.CommitCutoff(raw, std::nullopt));
            return;
        }
        rawCutoff_ = &raw;
        inputInterrupted_ = interrupted;
        const auto frame = inputHost_->RunFrame();
        rawCutoff_ = nullptr;
        if (frame.HasError()) {
            inputHost_.reset();
            inputDispatch_ = {};
            static_cast<void>(input_.CommitCutoff(raw, std::nullopt));
        }
    }

    /** @copydoc XR::IXRSessionResources::Release */
    void OpenXRQualificationFrame::Release(XRSessionPreparation, const XRSessionId &) noexcept {
        // The Activity retains exact partial native resources until its typed ordered retirement finishes.
    }

    /** @copydoc XR::OpenXRInternal::IOpenXRCompositionSpace::Borrow */
    Result<XrSpace> OpenXRQualificationFrame::Borrow(const XRCoordinateSpace &space) const {
        return input_.Native().BorrowPresentationReference(space);
    }

    /** @copydoc OpenXRQualificationFrame::OpenFrame */
    Result<void> OpenXRQualificationFrame::OpenFrame() {
        using Outcome = Result<void>;
        const auto waited = compositor_.Wait();
        if (waited.HasError())
            return Outcome::Failure(waited.ErrorValue());
        ++framesWaited_;
        const auto frame = waited.Value().frame;
        if (!frame.IsValid())
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        if (auto begun = compositor_.Begin(frame); begun.HasError())
            return begun;
        const auto snapshot = frames_.Snapshot();
        if (!snapshot.renderAdmitted)
            return compositor_.EndEmpty(frame);
        auto views = input_.Native().LocateProjectionViews(session_, snapshot.predictedDisplayTime, StereoViews);
        if (views.HasError())
            return Outcome::Failure(views.ErrorValue());
        constexpr auto ValidViews = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;
        if ((views.Value().flags & ValidViews) != ValidViews) {
            if (frames_.Abort(frame) != XRFrameStatus::Ok)
                return Outcome::Failure(MakeError(XRErrors::OperationIncompatible));
            return compositor_.EndEmpty(frame);
        }
        if (frames_.LocateViews(frame, views.Value().count) != XRFrameStatus::Ok)
            return Outcome::Failure(MakeError(XRErrors::ViewPlanInvalid));
        views_.emplace(std::move(views).Value());
        return swapchain_.Acquire();
    }

    /** @copydoc OpenXRQualificationFrame::Submit */
    Result<void> OpenXRQualificationFrame::Submit(const XRFrameSnapshot &snapshot) {
        using Outcome = Result<void>;
        const auto clock = native_.BorrowFeatureProvider(*clock_);
        if (clock.HasError())
            return Outcome::Failure(clock.ErrorValue());
        const auto now = SampleOpenXRPlatformTime(clock.Value().native.instance, clock.Value().function);
        if (now.HasError())
            return Outcome::Failure(now.ErrorValue());
        if (const auto current = native_.BorrowFeatureProvider(*clock_); current.HasError())
            return Outcome::Failure(current.ErrorValue());
        const XRTimeEvidence time{now.Value(), {}, snapshot.predictedDisplayTime};
        const auto configuration = snapshot.frame.configuration;
        const auto revision = XRViewConfigurationRevision::Create(1).Value();
        std::array<XRViewDescriptor, StereoViews> views{};
        std::array<XRExternalRenderTargetDescriptor, StereoViews> targets{};
        for (std::uint32_t eye = 0; eye < StereoViews; ++eye) {
            views[eye] = ProjectionView(*views_, eye, time, recommended_[eye], maximum_[eye]);
            targets[eye] = {.view = views[eye].id,
                            .target = image_->image.target,
                            .image = image_->image,
                            .format = texture_.format,
                            .usage = texture_.usage,
                            .allocationExtent = texture_.extent,
                            .renderRectangle = NativeProjectionResolution::Rectangle(recommended_[eye], 100),
                            .arrayLayer = eye,
                            .arrayLayerCount = StereoViews};
        }
        const std::array images{image_->image};
        auto plan = XRViewRenderPlan::Create({.configuration = {.session = session_,
                                                                .id = configuration,
                                                                .revision = revision,
                                                                .type = XRViewConfigurationType::PrimaryStereo,
                                                                .viewCount = StereoViews},
                                              .predictedDisplayTime = snapshot.predictedDisplayTime,
                                              .views = views,
                                              .targets = targets,
                                              .acquiredImages = images},
                                             session_, configuration, revision, views_->reference.worldOriginRevision, StereoViews,
                                             {XRViewAdmissionMode::PrimaryStereo, StereoViews});
        if (plan.HasError())
            return Outcome::Failure(plan.ErrorValue());
        const auto cleared = clear_->Submit(snapshot.frame.sequence, image_->texture);
        if (cleared.HasError())
            return Outcome::Failure(cleared.ErrorValue());
        gpu_.emplace(cleared.Value());
        if (frames_.Submit(snapshot.frame, images) != XRFrameStatus::Ok)
            return Outcome::Failure(MakeError(XRErrors::OperationIncompatible));
        plan_.emplace(std::move(plan).Value());
        submitted_ = true;
        return Outcome::Success();
    }

    /** @copydoc OpenXRQualificationFrame::FinishFrame */
    Result<void> OpenXRQualificationFrame::FinishFrame(const XRFrameId &frame) {
        const std::array targets{NativeProjectionTarget{&swapchain_, image_ ? image_->image : XRSwapchainImageId{}}};
        const auto ended = submitted_ && !observation_ ? compositor_.EndProjection(frame, *plan_, targets) : compositor_.EndEmpty(frame);
        if (ended.HasError())
            return ended;
        if (submitted_ && !observation_)
            observation_.emplace(Result<void>::Success());
        views_.reset();
        image_.reset();
        plan_.reset();
        trackedImage_ = false;
        submitted_ = false;
        return Result<void>::Success();
    }

    /** @copydoc OpenXRQualificationFrame::ObserveGpu */
    Result<bool> OpenXRQualificationFrame::ObserveGpu() {
        if (!gpu_)
            return Result<bool>::Success(true);
        const auto observed = renderer_.ObserveSubmission(*gpu_);
        if (observed.HasValue() && observed.Value())
            gpu_.reset();
        return observed;
    }

    /** @copydoc OpenXRQualificationFrame::ProgressFrame */
    Result<bool> OpenXRQualificationFrame::ProgressFrame() {
        using Outcome = Result<bool>;
        const auto snapshot = frames_.Snapshot();
        if (snapshot.phase == XRFramePhase::Idle)
            return Outcome::Success(true);
        if (observation_ && snapshot.renderAdmitted && snapshot.phase != XRFramePhase::Aborting &&
            frames_.Abort(snapshot.frame) != XRFrameStatus::Ok)
            return Outcome::Failure(MakeError(XRErrors::OperationIncompatible));
        if (swapchain_.Phase() == NativeSwapchainPhase::Acquired) {
            const auto waited = swapchain_.Wait(0);
            if (waited.HasError() || !waited.Value())
                return waited;
        }
        if (!observation_ && !image_ && swapchain_.Phase() == NativeSwapchainPhase::Ready) {
            auto imported = swapchain_.Import();
            if (imported.HasError())
                return Outcome::Failure(imported.ErrorValue());
            image_.emplace(std::move(imported).Value());
            if (frames_.Acquire(snapshot.frame, image_->image) != XRFrameStatus::Ok)
                return Outcome::Failure(MakeError(XRErrors::OperationIncompatible));
            trackedImage_ = true;
            if (auto submitted = Submit(snapshot); submitted.HasError())
                return Outcome::Failure(submitted.ErrorValue());
        }
        const auto gpu = ObserveGpu();
        if (gpu.HasError() || !gpu.Value())
            return gpu;
        if (swapchain_.Phase() != NativeSwapchainPhase::Available) {
            const auto released = swapchain_.PollRelease();
            if (released.HasError() || !released.Value())
                return released;
            if (trackedImage_ && frames_.Release(snapshot.frame, image_->image) != XRFrameStatus::Ok)
                return Outcome::Failure(MakeError(XRErrors::OperationIncompatible));
            trackedImage_ = false;
        }
        const auto ended = FinishFrame(snapshot.frame);
        return ended.HasValue() ? Outcome::Success(true) : Outcome::Failure(ended.ErrorValue());
    }

    /** @copydoc OpenXRQualificationFrame::Pump */
    void OpenXRQualificationFrame::Pump(bool resumed, const Input::RawInputSnapshot *raw, bool windowFocusInterrupted) {
        if (!eventBound_ || lost_)
            return;
        if ((!resumed || std::chrono::steady_clock::now() >= deadline_) && !observation_)
            Fail(MakeError(XRErrors::OperationUnavailable));
        const auto events = events_.Poll(resumed && !observation_);
        if (events.HasError()) {
            Fail(events.ErrorValue());
            if (raw && !Finished())
                PumpInput(*raw, true);
            return;
        }
        if (events.Value().loss != NativeSessionEventLoss::None) {
            lost_ = true;
            Fail(MakeError(XRErrors::IdentityStale));
            return;
        }
        if ((events.Value().exitRequested || events.Value().referenceChange) && !observation_)
            Fail(MakeError(XRErrors::OperationUnavailable));
        if (raw && !Finished()) {
            PumpInput(*raw, observation_.has_value() || windowFocusInterrupted || events.Value().actionsInterrupted ||
                                events.Value().bindingsChanged || events.Value().morePending);
        }
        const auto tail = ProgressFrame();
        if (tail.HasError()) {
            Fail(tail.ErrorValue());
            return;
        }
        if (!tail.Value() || observation_ || !sessions_.Snapshot().admitsFrames || events.Value().morePending)
            return;
        if (framesWaited_ >= MaximumFrameAttempts) {
            Fail(MakeError(XRErrors::OperationUnavailable));
            return;
        }
        if (const auto opened = OpenFrame(); opened.HasError())
            Fail(opened.ErrorValue());
    }

    /** @copydoc OpenXRQualificationFrame::Fail */
    void OpenXRQualificationFrame::Fail(const Error &error) {
        if (!observation_ || observation_->HasValue())
            observation_.emplace(Result<void>::Failure(error));
    }

    /** @copydoc OpenXRQualificationFrame::Finished */
    bool OpenXRQualificationFrame::Finished() const noexcept {
        return observation_ && (lost_ || (frames_.Snapshot().phase == XRFramePhase::Idle && !events_.Running()));
    }

    /** @copydoc OpenXRQualificationFrame::Observation */
    const Result<void> *OpenXRQualificationFrame::Observation() const noexcept {
        return Finished() ? &*observation_ : nullptr;
    }

    /** @copydoc OpenXRQualificationFrame::Retire */
    Result<bool> OpenXRQualificationFrame::Retire() {
        if (!Finished())
            Pump(false);
        if (eventBound_ && !Finished())
            return Result<bool>::Success(false);
        if (const auto stopped = compositor_.BeginShutdown(); stopped.HasError())
            return Result<bool>::Failure(stopped.ErrorValue());
        const auto gpu = ObserveGpu();
        if (gpu.HasError() || !gpu.Value())
            return gpu;
        const auto images = lost_ ? swapchain_.CloseAfterSessionLoss(session_) : swapchain_.Close();
        if (images.HasError() || !images.Value())
            return images;
        if (clock_) {
            native_.RevokeFeatureProvider(*clock_);
            clock_.reset();
        }
        return Result<bool>::Success(true);
    }

    /** @copydoc OpenXRQualificationFrame::FinishRetirement */
    Result<void> OpenXRQualificationFrame::FinishRetirement() {
        const auto reset = compositor_.ResetAfterQuiescence();
        if (reset.HasError())
            return reset;
        frames_.ResetAfterQuiescence();
        sessions_.Shutdown();
        return Result<void>::Success();
    }
}  // namespace Horo::AndroidQualification
