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
    }

    /** @brief Keeps the native swapchain and its borrowed images on the frontend's configured graphics queue. */
    OpenXRRendererSessionProbe::ProjectionTarget::ProjectionTarget(Render::RenderFrontend &renderer, OpenXRRendererVulkanBinding &binding,
                                                                   OpenXRNativeSession &native, const XrGraphicsBindingVulkan2KHR &graphics,
                                                                   Render::Detail::VulkanExternalViewDispatch views)
        : images(renderer, binding, graphics, GraphicsQueue, views), owner(native, images) {}

    /** @copydoc OpenXRRendererSessionProbe::OpenXRRendererSessionProbe */
    OpenXRRendererSessionProbe::OpenXRRendererSessionProbe(std::shared_ptr<const Platform::DynamicLibrary> loader,
                                                           NativeOpenXRAndroidApplication application, const Sha256Digest &digest)
        : selection_(MakeOpenXRQualificationSelection(digest)),
          binding_({&vkGetInstanceProcAddr, &vkDestroyInstance, &vkDestroyDevice}, graphics_),
          native_(std::move(loader), binding_, *this, std::move(application)) {}

    /** @copydoc OpenXRRendererSessionProbe::Run */
    void OpenXRRendererSessionProbe::Run(const Input::RawInputSnapshot &raw) {
        if (observation_ || retired_)
            return;
        try {
            observation_.emplace(Probe(raw));
        } catch (...) {
            observation_.emplace(Result<OpenXRSessionObservation>::Failure(MakeError(XRErrors::OperationUnavailable)));
        }
    }

    /** @copydoc OpenXRRendererSessionProbe::CompletedObservation */
    const Result<OpenXRSessionObservation> *OpenXRRendererSessionProbe::CompletedObservation() const noexcept {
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
    Result<OpenXRSessionObservation> OpenXRRendererSessionProbe::Probe([[maybe_unused]] const Input::RawInputSnapshot &raw) {
        using Outcome = Result<OpenXRSessionObservation>;
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
        const std::array extensions{NativeExtensionRequest{AndroidOpenXRInstanceExtension, true},
                                    NativeExtensionRequest{XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME}};
#else
        const std::array extensions{NativeExtensionRequest{AndroidOpenXRInstanceExtension, true}};
#endif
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

        const NativeSessionPreparation preparation{preflight.Value(), selection_.attempt};
        retireSession_ = true;
        if (const auto session = native_.PrepareSession(preparation, NativeSessionPreparationScope::Session); session.HasError())
            return Outcome::Failure(session.ErrorValue());
        const auto census = native_.DiscoverSession(preparation);
        if (census.HasError())
            return Outcome::Failure(census.ErrorValue());
        const auto &facts = census.Value();
        const auto spaces = std::span{facts.spaces}.first(facts.spaceCount);
        if (facts.formatCount == 0 || std::ranges::find(spaces, XR_REFERENCE_SPACE_TYPE_VIEW) == spaces.end() ||
            std::ranges::find(spaces, XR_REFERENCE_SPACE_TYPE_LOCAL) == spaces.end())
            return Outcome::Failure(MakeError(XRErrors::OperationUnsupported));
        try {
            projectionObservation_.emplace(PrepareProjectionTarget(preparation, facts, evidence.Value().getProc));
        } catch (...) {
            projectionObservation_.emplace(Result<OpenXRProjectionTargetObservation>::Failure(MakeError(XRErrors::OperationUnavailable)));
        }
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
        try {
            input_.emplace(native_);
            inputObservation_.emplace(input_->Prepare(preparation, evidence.Value().getProc, raw));
        } catch (...) {
            inputObservation_.emplace(Result<OpenXRQualificationInputObservation>::Failure(MakeError(XRErrors::OperationUnavailable)));
        }
#endif
        return Outcome::Success({facts.spaceCount, facts.formatCount});
    }

    /** @copydoc OpenXRRendererSessionProbe::Retire */
    Result<bool> OpenXRRendererSessionProbe::Retire() {
        using Outcome = Result<bool>;
        if (retired_)
            return Outcome::Success(true);
#if defined(HORO_ANDROID_QUALIFICATION_OPENXR_INPUT)
        if (input_) {
            if (const auto retired = input_->Close(); retired.HasError())
                return Outcome::Failure(retired.ErrorValue());
            input_.reset();
        }
#endif
        if (projection_) {
            const auto closed = projection_->owner.Close();
            if (closed.HasError() || !closed.Value())
                return closed;
            projection_.reset();
        }
        if (retireSession_) {
            if (const auto retired = native_.RetireSession(); retired.HasError())
                return Outcome::Failure(retired.ErrorValue());
            retireSession_ = false;
        }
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

    /** @copydoc IOpenXRCompositionFence::ValidatePreparation */
    Result<void> OpenXRRendererSessionProbe::ValidatePreparation(const XRLoaderPreflightSnapshot &snapshot,
                                                                 XRLoaderPreflightAttempt attempt) const {
        if (attempt != selection_.attempt || snapshot.ProductMode() != selection_.productMode ||
            snapshot.RuntimeGeneration().Value() != attempt.Value())
            return Result<void>::Failure(MakeError(XRErrors::LoaderPreflightStale));
        return ValidateXRLoaderPreflight(snapshot, attempt, selection_.backend, selection_.installRecord, selection_.productProfile);
    }

    /** @copydoc IOpenXRCompositionFence::Validate */
    Result<void> OpenXRRendererSessionProbe::Validate(const XRSessionId &, const XRLoaderPreflightSnapshot &, const XRFeaturePlan &) const {
        return Result<void>::Failure(MakeError(XRErrors::OperationUnsupported));
    }
}  // namespace Horo::AndroidQualification
