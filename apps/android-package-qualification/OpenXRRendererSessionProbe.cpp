#include "OpenXRRendererSessionProbe.h"

#include "Horo/XR/XRErrors.h"

#include <algorithm>
#include <array>
#include <bit>
#include <utility>

namespace Horo::AndroidQualification {
    using namespace XR;
    using namespace XR::OpenXRInternal;

    namespace {
        constexpr Render::RenderQueueId GraphicsQueue{1};
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
        constexpr auto ApiPolicy = Render::VulkanHostApiPolicy::AllowShaderFree12;
#else
        constexpr auto ApiPolicy = Render::VulkanHostApiPolicy::Core13;
#endif
    }  // namespace

    /** @brief Keeps the native swapchain and its borrowed images on the frontend's configured graphics queue. */
    OpenXRRendererSessionProbe::ProjectionTarget::ProjectionTarget(Render::RenderFrontend &renderer, OpenXRRendererVulkanBinding &binding,
                                                                   OpenXRNativeSession &native, const XrGraphicsBindingVulkan2KHR &graphics,
                                                                   Render::Detail::VulkanExternalViewDispatch views)
        : images(renderer, binding, graphics, GraphicsQueue, views), owner(native, images) {}

    /** @copydoc OpenXRRendererSessionProbe::OpenXRRendererSessionProbe */
    OpenXRRendererSessionProbe::OpenXRRendererSessionProbe(std::shared_ptr<const Platform::DynamicLibrary> loader,
                                                           NativeOpenXRAndroidApplication application, const Sha256Digest &digest)
        : selection_(MakeOpenXRQualificationSelection(digest)),
          binding_({&vkGetInstanceProcAddr, &vkDestroyInstance, &vkDestroyDevice}, graphics_, ApiPolicy),
          native_(std::move(loader), binding_, *this, std::move(application)) {}

    /** @copydoc OpenXRRendererSessionProbe::Run */
    void OpenXRRendererSessionProbe::Run(const Input::RawInputSnapshot &raw) {
        if (observation_ || retired_)
            return;
        try {
            observation_.emplace(Probe(raw));
        } catch (...) {
            observation_.emplace(Result<OpenXRRendererSessionObservation>::Failure(MakeError(XRErrors::OperationUnavailable)));
        }
    }

    /** @copydoc OpenXRRendererSessionProbe::CompletedObservation */
    const Result<OpenXRRendererSessionObservation> *OpenXRRendererSessionProbe::CompletedObservation() const noexcept {
        return retired_ && observation_ ? &*observation_ : nullptr;
    }

    /** @copydoc OpenXRRendererSessionProbe::CompletedProjectionTarget */
    const Result<OpenXRProjectionTargetObservation> *OpenXRRendererSessionProbe::CompletedProjectionTarget() const noexcept {
        return retired_ && projectionObservation_ ? &*projectionObservation_ : nullptr;
    }

#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
    /** @copydoc OpenXRRendererSessionProbe::CompletedInput */
    const Result<OpenXRQualificationInputObservation> *OpenXRRendererSessionProbe::CompletedInput() const noexcept {
        return retired_ && inputObservation_ ? &*inputObservation_ : nullptr;
    }
#endif

    /** @copydoc OpenXRRendererSessionProbe::InitializeRenderer */
    Result<void> OpenXRRendererSessionProbe::InitializeRenderer() {
        if (auto registered = Render::RegisterVulkanRenderBackend(registry_, binding_, &graphics_); registered.HasError())
            return registered;
        if (auto sealed = registry_.Seal(); sealed.HasError())
            return sealed;
        const Render::RenderBackendConfig config{.requirePresentation = false,
                                                 .maxFramesInFlight = 1,
                                                 .queueAssignments = {{Render::RenderQueueRole::Graphics, GraphicsQueue},
                                                                      {Render::RenderQueueRole::Transfer, GraphicsQueue}}};
        auto renderer = Render::RenderFrontend::Create(registry_, Render::GetVulkanRenderBackendModuleInfo().id, config);
        if (renderer.HasError())
            return Result<void>::Failure(renderer.ErrorValue());
        renderer_ = std::move(renderer).Value();
        return Result<void>::Success();
    }

    /** @copydoc OpenXRRendererSessionProbe::PrepareProjectionTarget */
    Result<OpenXRProjectionTargetObservation> OpenXRRendererSessionProbe::PrepareProjectionTarget(const NativeSessionPreparation &session,
                                                                                                  const NativeSessionCensus &census,
                                                                                                  PFN_xrGetInstanceProcAddr getProc) {
        using Outcome = Result<OpenXRProjectionTargetObservation>;
        const auto system = native_.DiscoverSystem(session.activeAttempt);
        if (system.HasError())
            return Outcome::Failure(system.ErrorValue());
        const auto &support = renderer_->Capabilities().support;
        const auto color = SelectOpenXRStereoProjectionColor(support, system.Value(), census);
        if (color.HasError())
            return Outcome::Failure(color.ErrorValue());
        const auto binding = binding_.BorrowPreparedBinding();
        if (binding.HasError())
            return Outcome::Failure(binding.ErrorValue());
        const auto *port = graphics_.Port();
        if (!port)
            return Outcome::Failure(MakeError(XRErrors::CapabilityStale));
        const auto graphics = port->QueryGraphicsDevice();
        if (graphics.HasError())
            return Outcome::Failure(graphics.ErrorValue());
        const auto &device = graphics.Value();
        if (device.incarnation != support.deviceIncarnation || device.device != binding.Value()->device)
            return Outcome::Failure(MakeError(XRErrors::CapabilityStale));
        const Render::Detail::VulkanExternalViewDispatch views{std::bit_cast<PFN_vkCreateImageView>(
                                                                   vkGetDeviceProcAddr(device.device, "vkCreateImageView")),
                                                               std::bit_cast<PFN_vkDestroyImageView>(
                                                                   vkGetDeviceProcAddr(device.device, "vkDestroyImageView"))};
        if (!views.create || !views.destroy)
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        projection_.emplace(*renderer_, binding_, native_, *binding.Value(), views);
        if (const auto bound = projection_->images.Bind(projection_->owner); bound.HasError())
            return Outcome::Failure(bound.ErrorValue());
        const auto staged = projection_->owner.StageColorProjection(session, color.Value(), getProc);
        if (staged.HasError())
            return Outcome::Failure(staged.ErrorValue());
        return Outcome::Success({color.Value().extent, color.Value().format, color.Value().layerCount, staged.Value()});
    }

    /** @copydoc OpenXRRendererSessionProbe::Probe */
    Result<OpenXRRendererSessionObservation> OpenXRRendererSessionProbe::Probe([[maybe_unused]] const Input::RawInputSnapshot &raw) {
        using Outcome = Result<OpenXRRendererSessionObservation>;
        const auto prepared = PrepareRendererSession();
        if (prepared.HasError())
            return Outcome::Failure(prepared.ErrorValue());
        const auto &[preflight, resolver] = prepared.Value();
        const NativeSessionPreparation preparation{preflight, selection_.attempt};
        retireSession_ = true;
        if (const auto session = native_.PrepareSession(preparation, NativeSessionPreparationScope::Session); session.HasError())
            return Outcome::Failure(session.ErrorValue());
        const auto api = binding_.PreparedGraphicsApi();
        if (api.HasError())
            return Outcome::Failure(api.ErrorValue());
        const auto census = native_.DiscoverSession(preparation);
        if (census.HasError())
            return Outcome::Failure(census.ErrorValue());
        const auto &facts = census.Value();
        const auto spaces = std::span{facts.spaces}.first(facts.spaceCount);
        if (facts.formatCount == 0 || std::ranges::find(spaces, XR_REFERENCE_SPACE_TYPE_VIEW) == spaces.end() ||
            std::ranges::find(spaces, XR_REFERENCE_SPACE_TYPE_LOCAL) == spaces.end())
            return Outcome::Failure(MakeError(XRErrors::OperationUnsupported));
        try {
            projectionObservation_.emplace(PrepareProjectionTarget(preparation, facts, resolver));
        } catch (...) {
            projectionObservation_.emplace(Result<OpenXRProjectionTargetObservation>::Failure(MakeError(XRErrors::OperationUnavailable)));
        }
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
        PrepareInput(preparation, facts, resolver, raw);
#endif
        return Outcome::Success({{facts.spaceCount, facts.formatCount}, api.Value(), facts.displayRates});
    }

    /** @copydoc OpenXRRendererSessionProbe::PrepareRendererSession */
    Result<OpenXRRendererSessionProbe::PreparedRendererSession> OpenXRRendererSessionProbe::PrepareRendererSession() {
        using Outcome = Result<PreparedRendererSession>;
        const std::array extensions{
            NativeExtensionRequest{AndroidOpenXRInstanceExtension, true},
            NativeExtensionRequest{XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME},
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
            NativeExtensionRequest{XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME},
#endif
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
            NativeExtensionRequest{OpenXRPlatformTimeRoute().extension},
#endif
        };
        if (const auto discovered = native_.PrepareDiscovery({selection_, selection_.admittedLoaderVersions.minimum, extensions});
            discovered.HasError())
            return Outcome::Failure(discovered.ErrorValue());
        const auto evidence = native_.BorrowDiscovery(selection_.attempt);
        if (evidence.HasError())
            return Outcome::Failure(evidence.ErrorValue());
        const auto preflight =
            CreateXRLoaderPreflightSnapshot(selection_,
                                            {selection_.attempt, XRLoaderAvailability::Available, XRRuntimeAvailability::Available,
                                             XRSystemAvailability::Supported, evidence.Value().acceptedApi,
                                             XRRuntimeGeneration::Create(selection_.attempt.Value()).Value(), 3});
        if (preflight.HasError())
            return Outcome::Failure(preflight.ErrorValue());
        if (const auto selected = binding_.SelectRuntime(evidence.Value()); selected.HasError())
            return Outcome::Failure(selected.ErrorValue());
        if (const auto initialized = InitializeRenderer(); initialized.HasError())
            return Outcome::Failure(initialized.ErrorValue());
        return Outcome::Success({preflight.Value(), evidence.Value().getProc});
    }

#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
    /** @copydoc OpenXRRendererSessionProbe::PrepareInput */
    void OpenXRRendererSessionProbe::PrepareInput(const NativeSessionPreparation &preparation,
                                                  [[maybe_unused]] const NativeSessionCensus &facts, PFN_xrGetInstanceProcAddr resolver,
                                                  const Input::RawInputSnapshot &raw) {
        try {
            input_.emplace(native_);
            inputObservation_.emplace(input_->Prepare(preparation, resolver));
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
            StartFrame(preparation, facts, resolver);
            if (frame_ && !frameObservation_)
                return;
#endif
            CompleteInput(raw);
        } catch (...) {
            inputObservation_.emplace(Result<OpenXRQualificationInputObservation>::Failure(MakeError(XRErrors::OperationUnavailable)));
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
            FailFrame(MakeError(XRErrors::OperationUnavailable), OpenXRQualificationFrameFailure::Start);
#endif
        }
    }

    /** @copydoc OpenXRRendererSessionProbe::CompleteInput */
    void OpenXRRendererSessionProbe::CompleteInput(const Input::RawInputSnapshot &raw) {
        if (!inputObservation_ || inputObservation_->HasError())
            return;
        const auto neutral = input_->CommitNeutral(raw);
        if (neutral.HasError())
            inputObservation_.emplace(Result<OpenXRQualificationInputObservation>::Failure(neutral.ErrorValue()));
        else
            neutralCommitted_ = true;
    }
#endif

#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
    /** @copydoc OpenXRRendererSessionProbe::FailFrame */
    void OpenXRRendererSessionProbe::FailFrame(const Error &error, const OpenXRQualificationFrameFailure phase) {
        frameObservation_.emplace(OpenXRQualificationFrameObservation{Result<void>::Failure(error), phase});
    }

    /** @copydoc OpenXRRendererSessionProbe::StartFrame */
    void OpenXRRendererSessionProbe::StartFrame(const NativeSessionPreparation &preparation, const NativeSessionCensus &facts,
                                                PFN_xrGetInstanceProcAddr resolver) {
        if (inputObservation_->HasError() || projectionObservation_->HasError()) {
            FailFrame(MakeError(XRErrors::OperationUnsupported), OpenXRQualificationFrameFailure::Start);
            return;
        }
        const auto system = native_.DiscoverSystem(preparation.activeAttempt);
        if (system.HasError()) {
            FailFrame(system.ErrorValue(), OpenXRQualificationFrameFailure::Start);
            return;
        }
        frame_.emplace(native_, projection_->owner, projection_->images, *input_, *renderer_, preparation.preflight,
                       NativeOpenXRDispatch{resolver});
        if (const auto started = frame_->Start(system.Value(), facts); started.HasError())
            FailFrame(started.ErrorValue(), OpenXRQualificationFrameFailure::Start);
    }

    /** @copydoc OpenXRRendererSessionProbe::PumpFrame */
    bool OpenXRRendererSessionProbe::PumpFrame(bool resumed, const Input::RawInputSnapshot &raw, bool windowFocusInterrupted) {
        if (!frame_ || frameObservation_)
            return true;
        try {
            frame_->Pump(resumed, &raw, windowFocusInterrupted);
            const auto *outcome = frame_->Observation();
            if (!outcome)
                return false;
            CompleteInput(raw);
            if (outcome->HasValue() && inputObservation_->HasError())
                FailFrame(inputObservation_->ErrorValue(), OpenXRQualificationFrameFailure::InputNeutral);
            else
                frameObservation_.emplace(OpenXRQualificationFrameObservation{*outcome, frame_->FailurePhase()});
        } catch (...) {
            FailFrame(MakeError(XRErrors::OperationUnavailable), OpenXRQualificationFrameFailure::Internal);
        }
        return true;
    }

    /** @copydoc OpenXRRendererSessionProbe::CompletedFrame */
    const OpenXRQualificationFrameObservation *OpenXRRendererSessionProbe::CompletedFrame() const noexcept {
        return retired_ && frameObservation_ ? &*frameObservation_ : nullptr;
    }
#endif

    /** @copydoc OpenXRRendererSessionProbe::Retire */
    Result<bool> OpenXRRendererSessionProbe::Retire() {
        using Outcome = Result<bool>;
        if (retired_)
            return Outcome::Success(true);
        const auto session = RetireSessionTree();
        if (session.HasError() || !session.Value())
            return session;
        if (renderer_) {
            if (const auto begun = renderer_->BeginShutdown(); begun.HasError())
                return Outcome::Failure(begun.ErrorValue());
            const auto progress = renderer_->PollDrain();
            if (progress.HasError())
                return Outcome::Failure(progress.ErrorValue());
            if (progress.Value() == Render::RenderBackendDrainProgress::Pending)
                return Outcome::Success(false);
            renderer_.reset();
        }
        if (const auto closed = native_.Close(); closed.HasError())
            return Outcome::Failure(closed.ErrorValue());
        retired_ = true;
        return Outcome::Success(true);
    }

    /** @copydoc OpenXRRendererSessionProbe::RetireSessionTree */
    Result<bool> OpenXRRendererSessionProbe::RetireSessionTree() {
        using Outcome = Result<bool>;
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
        if (frame_ && retireSession_) {
            const auto retirement = frame_->Retire();
            if (retirement.HasError() || !retirement.Value())
                return retirement;
            if (!frameObservation_)
                FailFrame(MakeError(XRErrors::OperationUnavailable), OpenXRQualificationFrameFailure::Retirement);
        }
#endif
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
        if (input_) {
            if (inputObservation_ && inputObservation_->HasValue() && !neutralCommitted_)
                inputObservation_.emplace(Result<OpenXRQualificationInputObservation>::Failure(MakeError(XRErrors::OperationUnavailable)));
            if (const auto retired = input_->Close(); retired.HasError())
                return Outcome::Failure(retired.ErrorValue());
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
            if (!frame_)
#endif
                input_.reset();
        }
#endif
        if (projection_) {
            const auto closed = projection_->owner.Close();
            if (closed.HasError() || !closed.Value())
                return closed;
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
            if (!frame_)
#endif
                projection_.reset();
        }
        if (retireSession_) {
            if (const auto retired = native_.RetireSession(); retired.HasError())
                return Outcome::Failure(retired.ErrorValue());
            retireSession_ = false;
        }
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
        if (frame_) {
            if (const auto reset = frame_->FinishRetirement(); reset.HasError())
                return Outcome::Failure(reset.ErrorValue());
            frame_.reset();
            input_.reset();
            projection_.reset();
        }
#endif
        return Outcome::Success(true);
    }

    /** @copydoc IOpenXRCompositionFence::ValidatePreparation */
    Result<void> OpenXRRendererSessionProbe::ValidatePreparation(const XRLoaderPreflightSnapshot &snapshot,
                                                                 XRLoaderPreflightAttempt attempt) const {
        if (attempt != selection_.attempt || snapshot.ProductMode() != selection_.productMode ||
            snapshot.RuntimeGeneration().Value() != attempt.Value())
            return Result<void>::Failure(MakeError(XRErrors::LoaderPreflightStale));
        return ValidateXRLoaderPreflight(snapshot, attempt, selection_.backend, selection_.installRecord, selection_.productProfile);
    }

    /** @copydoc IOpenXRCompositionFence::Validate */
    Result<void> OpenXRRendererSessionProbe::Validate([[maybe_unused]] const XRSessionId &session,
                                                      [[maybe_unused]] const XRLoaderPreflightSnapshot &snapshot,
                                                      [[maybe_unused]] const XRFeaturePlan &plan) const {
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_FRAME)
        if (frame_) {
            if (const auto current = ValidatePreparation(snapshot, snapshot.Attempt()); current.HasError())
                return current;
            return frame_->Validate(session, snapshot, plan);
        }
#endif
        return Result<void>::Failure(MakeError(XRErrors::OperationUnsupported));
    }
}  // namespace Horo::AndroidQualification
