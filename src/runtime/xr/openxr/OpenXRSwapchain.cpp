#include "host/OpenXRSwapchain.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>

namespace Horo::XR::OpenXRInternal {
    namespace {
        constexpr std::uint32_t MaximumImages = 64;
        constexpr XrDuration MaximumWait = 100'000'000;

        /** @brief Preserves the official operation and numeric native failure without device identifiers. */
        [[nodiscard]] Error NativeFailure(const char *operation, const XrResult result) {
            const auto &code = result == XR_ERROR_FUNCTION_UNSUPPORTED || result == XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED
                                   ? XRErrors::OperationUnsupported
                                   : XRErrors::OperationUnavailable;
            return MakeError(code, std::format("OpenXR {} failed; native result={}", operation, static_cast<std::int32_t>(result)));
        }

        /** @brief Recognizes the native outcomes that invalidate the current foveation target. */
        bool FoveationSessionLost(const XrResult result) noexcept {
            return result == XR_SESSION_LOSS_PENDING || result == XR_ERROR_SESSION_LOST || result == XR_ERROR_INSTANCE_LOST;
        }

        /** @brief Count actual runtime responses without recording profile selection or eye coordinates. */
        NativeSwapchainMetricOutcome FoveationOutcome(const XrResult result) noexcept {
            using enum NativeSwapchainMetricOutcome;
            if (result == XR_SUCCESS)
                return FoveationApplied;
            return FoveationSessionLost(result) ? FoveationOwnerLost : FoveationFailed;
        }

        /** @brief Maps declared Horo uses without introducing additional native uses. */
        [[nodiscard]] XrSwapchainUsageFlags NativeUsage(const Render::RenderTextureDescriptor &texture,
                                                        const NativeSwapchainRole role) noexcept {
            using Render::HasTextureUsage;
            using enum Render::RenderTextureUsage;
            XrSwapchainUsageFlags usage{};
            if (HasTextureUsage(texture.usage, RenderAttachment))
                usage |= IsDepthSwapchain(role) ? XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
            if (HasTextureUsage(texture.usage, Sampled))
                usage |= XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
            if (HasTextureUsage(texture.usage, Storage))
                usage |= XR_SWAPCHAIN_USAGE_UNORDERED_ACCESS_BIT;
            if (HasTextureUsage(texture.usage, CopySource))
                usage |= XR_SWAPCHAIN_USAGE_TRANSFER_SRC_BIT;
            if (HasTextureUsage(texture.usage, CopyDestination))
                usage |= XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
            return usage;
        }

        /** @brief Identifies formats requiring a depth swapchain role. */
        [[nodiscard]] bool IsDepthFormat(const Render::RenderTextureFormat format) noexcept {
            using enum Render::RenderTextureFormat;
            return format == Depth16Unorm || format == Depth24Stencil8 || format == Depth32Float || format == Depth32FloatStencil8;
        }

        /** @brief Validates the stereo color attachment before either projection path allocates native images. */
        [[nodiscard]] bool ValidStereoColorProjection(const Render::RenderTextureDescriptor &texture) noexcept {
            return texture.IsValid() && texture.layerCount == 2 && texture.sampleCount == 1 && texture.mipCount == 1 &&
                   texture.dimension == Render::RenderTextureDimension::TwoD && !IsDepthFormat(texture.format) &&
                   Render::HasTextureUsage(texture.usage, Render::RenderTextureUsage::RenderAttachment);
        }

        /** @brief Enforces an allocation shape the native base swapchain contract can describe. */
        [[nodiscard]] bool ValidRequest(const NativeSwapchainRequest &request) noexcept {
            return request.target.IsValid() && request.role < NativeSwapchainRole::Count &&
                   request.foveation < NativeSwapchainFoveation::Count && request.texture.IsValid() &&
                   request.texture.dimension == Render::RenderTextureDimension::TwoD && request.texture.mipCount == 1 &&
                   request.texture.layerCount <= XRViewRenderHardLimits::MaximumArrayLayers &&
                   IsDepthFormat(request.texture.format) == IsDepthSwapchain(request.role) &&
                   request.reprojection.has_value() == IsReprojectionSwapchain(request.role);
        }

        /** @brief Checks the bounded motion/depth allocation class before calling native discovery. */
        bool ValidReprojectionDescriptor(const Render::RenderTextureDescriptor &descriptor, const NativeSwapchainRole role) noexcept {
            using Render::RenderTextureUsage;
            using enum Render::RenderTextureFormat;
            const bool format = role == NativeSwapchainRole::Motion
                                    ? descriptor.format == Rgba16Float || descriptor.format == Rgba32Float
                                    : descriptor.format == Depth16Unorm || descriptor.format == Depth32Float;
            return IsReprojectionSwapchain(role) && format && descriptor.IsValid() &&
                   descriptor.dimension == Render::RenderTextureDimension::TwoD && descriptor.mipCount == 1 &&
                   descriptor.sampleCount == 1 &&
                   Render::HasTextureUsage(descriptor.usage, RenderTextureUsage::RenderAttachment | RenderTextureUsage::Sampled);
        }

        /** @brief Admits the concrete motion/depth allocation shape for an observed enabled native provider. */
        Result<void> ValidateReprojectionTuple(const Render::RenderTextureDescriptor &descriptor,
                                               const NativeReprojectionAllocation &selection, const NativeReprojectionOffer &observed) {
            if (selection.route == NativeReprojectionRoute::None || selection.route != observed.route ||
                !std::ranges::all_of(observed.extents, &Render::FramebufferExtent::IsValid))
                return Result<void>::Failure(MakeError(XRErrors::OperationUnsupported));
            const auto &left = observed.extents.front();
            const auto &right = observed.extents.back();
            const Render::FramebufferExtent storage{std::max(left.width, right.width), std::max(left.height, right.height)};
            if (descriptor.layerCount != observed.extents.size() || descriptor.extent != storage ||
                selection.eyeExtents != observed.extents)
                return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc OpenXRSwapchain::OpenXRSwapchain */
    OpenXRSwapchain::OpenXRSwapchain(OpenXRNativeSession &session, IOpenXRSwapchainImages &images,
                                     const NativeSwapchainMetricHandles &metrics) noexcept
        : session_(&session), images_(&images), metrics_(metrics) {}

    void OpenXRSwapchain::RecordOutcome(const NativeSwapchainMetricOutcome outcome) const noexcept {
        metrics_.outcomes[static_cast<std::size_t>(outcome)].Add();
    }

    /** @copydoc OpenXRSwapchain::RecordPendingSessionLoss */
    Error OpenXRSwapchain::RecordPendingSessionLoss(const NativeSwapchainMetricOutcome outcome, const char *operation) {
        lost_ = true;
        releasedImage_ = {};
        RecordOutcome(outcome);
        return NativeFailure(operation, XR_SESSION_LOSS_PENDING);
    }

    /** @copydoc OpenXRSwapchain::RecordImageFailure */
    Error OpenXRSwapchain::RecordImageFailure(const NativeSwapchainMetricOutcome outcome, const char *operation, const XrResult result) {
        RecordOutcome(outcome);
        ownerLoss_ = ClassifyOwnerLoss(result);
        lost_ = ownerLoss_ != NativeOwnerLoss::None;
        imageProtocolFault_ = XR_SUCCEEDED(result);
        if (lost_ || imageProtocolFault_)
            releasedImage_ = {};
        return NativeFailure(operation, result);
    }

    /** @copydoc OpenXRSwapchain::~OpenXRSwapchain */
    OpenXRSwapchain::~OpenXRSwapchain() {
        HORO_INVARIANT_MSG(native_ == XR_NULL_HANDLE, "OpenXR swapchain requires successful explicit Close before destruction");
    }

    /** @copydoc OpenXRSwapchain::CheckThread */
    Result<void> OpenXRSwapchain::CheckThread() const {
        return thread_ == std::this_thread::get_id()
                   ? Result<void>::Success()
                   : Result<void>::Failure(
                         MakeError(XRErrors::OperationIncompatible, "OpenXR swapchain operation requires its control thread."));
    }

    /** @copydoc OpenXRSwapchain::CheckCurrent */
    Result<void> OpenXRSwapchain::CheckCurrent() const {
        if (auto thread = CheckThread(); thread.HasError())
            return thread;
        if (closing_ || lost_ || imageProtocolFault_ || native_ == XR_NULL_HANDLE || phase_ == NativeSwapchainPhase::Prepared)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));
        if (auto session = session_->Validate(request_.target.session); session.HasError())
            return session;
        return images_->Validate(request_);
    }

    /** @copydoc OpenXRSwapchain::DispatchFailure */
    Error OpenXRSwapchain::DispatchFailure(const char *name, const XrResult result) {
        return NativeFailure(name, result);
    }

    /** @copydoc OpenXRSwapchain::ReadRuntimeFormats */
    Result<OpenXRSwapchain::RuntimeFormats> OpenXRSwapchain::ReadRuntimeFormats(const XrSession session) const {
        using Outcome = Result<RuntimeFormats>;
        RuntimeFormats formats{};
        auto result = dispatch_.formats(session, 0, &formats.count, nullptr);
        if (result != XR_SUCCESS)
            return Outcome::Failure(NativeFailure("enumerate swapchain formats", result));
        if (formats.count == 0 || formats.count > formats.entries.size())
            return Outcome::Failure(MakeError(XRErrors::CapacityExceeded));
        const std::uint32_t capacity = formats.count;
        result = dispatch_.formats(session, capacity, &formats.count, formats.entries.data());
        if (result != XR_SUCCESS)
            return Outcome::Failure(NativeFailure("enumerate swapchain formats", result));
        if (formats.count == 0 || formats.count > capacity)
            return Outcome::Failure(MakeError(XRErrors::CapacityExceeded));
        return Outcome::Success(std::move(formats));
    }

    /** @copydoc OpenXRSwapchain::SelectRuntimeFormat */
    Result<std::int64_t> OpenXRSwapchain::SelectRuntimeFormat(const XrSession session) const {
        const auto formats = ReadRuntimeFormats(session);
        if (formats.HasError())
            return Result<std::int64_t>::Failure(formats.ErrorValue());
        const auto available = std::span{formats.Value().entries}.first(formats.Value().count);
        const auto format = images_->SelectFormat(request_, available);
        if (format.HasError())
            return Result<std::int64_t>::Failure(format.ErrorValue());
        if (std::ranges::find(available, format.Value()) == available.end())
            return Result<std::int64_t>::Failure(
                MakeError(XRErrors::OperationIncompatible, "Renderer selected an unadvertised runtime format."));
        return format;
    }

    /** @copydoc OpenXRSwapchain::CreateAllocation */
    Result<void> OpenXRSwapchain::CreateAllocation(const XrSession session, const Render::RenderTextureDescriptor &texture,
                                                   const NativeSwapchainRole role, const std::int64_t format) {
        const XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO,
                                         nullptr,
                                         0,
                                         NativeUsage(texture, role),
                                         format,
                                         texture.sampleCount,
                                         texture.extent.width,
                                         texture.extent.height,
                                         1,
                                         texture.layerCount,
                                         texture.mipCount};
        XrSwapchain created{XR_NULL_HANDLE};
        auto result = dispatch_.create(session, &info, &created);
        // A loss-pending creation can still return a swapchain that must be destroyed.
        if (XR_SUCCEEDED(result))
            native_ = created;
        if (result != XR_SUCCESS)
            return Result<void>::Failure(NativeFailure("create swapchain", result));
        if (native_ == XR_NULL_HANDLE)
            return Result<void>::Failure(MakeError(XRErrors::OperationInvalid));
        result = dispatch_.enumerate(native_, 0, &count_, nullptr);
        if (result != XR_SUCCESS)
            return Result<void>::Failure(NativeFailure("enumerate swapchain images", result));
        if (count_ == 0 || count_ > MaximumImages)
            return Result<void>::Failure(MakeError(XRErrors::CapacityExceeded));
        return Result<void>::Success();
    }

    /** @copydoc OpenXRSwapchain::Prepare */
    Result<void> OpenXRSwapchain::Prepare(const NativeSessionBorrow &session) {
        const auto format = SelectRuntimeFormat(session.session);
        if (format.HasError())
            return Result<void>::Failure(format.ErrorValue());
        if (auto sessionState = session_->Validate(request_.target.session); sessionState.HasError())
            return sessionState;
        if (auto device = images_->Validate(request_); device.HasError())
            return device;
        if (auto created = CreateAllocation(session.session, request_.texture, request_.role, format.Value()); created.HasError())
            return created;
        const OpenXRSwapchainImageEnumeration enumeration{native_, dispatch_.enumerate};
        if (auto images = images_->Enumerate(request_, count_, enumeration); images.HasError())
            return images;
        if (auto sessionState = session_->Validate(request_.target.session); sessionState.HasError())
            return sessionState;
        if (auto device = images_->Validate(request_); device.HasError())
            return device;
        releasedImage_ = {};
        phase_ = NativeSwapchainPhase::Available;
        return Result<void>::Success();
    }

    /** @copydoc OpenXRSwapchain::AdmitReprojectionAllocation */
    Result<void> OpenXRSwapchain::AdmitReprojectionAllocation(const NativeSwapchainRequest &request) const {
        if (request.foveation != NativeSwapchainFoveation::None || !ValidReprojectionDescriptor(request.texture, request.role))
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        const auto &selection = *request.reprojection;
        const auto offer = session_->DiscoverReprojection(selection.attempt, request.target.session);
        if (offer.HasError())
            return Result<void>::Failure(offer.ErrorValue());
        return ValidateReprojectionTuple(request.texture, selection, offer.Value());
    }

    /** @copydoc OpenXRSwapchain::PrepareReprojection */
    Result<void> OpenXRSwapchain::PrepareReprojection(const NativeSessionPreparation &session, const NativeSessionBorrow &owner,
                                                      const NativePreparedReprojectionSwapchain &allocation) {
        const auto validate = [&]() -> Result<void> {
            if (auto device = images_->ValidatePrepared(allocation); device.HasError())
                return device;
            const auto current = session_->BorrowPreparedSession(session);
            if (current.HasError())
                return Result<void>::Failure(current.ErrorValue());
            if (current.Value().incarnation != owner.incarnation)
                return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
            return Result<void>::Success();
        };
        if (auto current = validate(); current.HasError())
            return current;
        const auto formats = ReadRuntimeFormats(owner.session);
        if (formats.HasError())
            return Result<void>::Failure(formats.ErrorValue());
        const auto available = std::span{formats.Value().entries}.first(formats.Value().count);
        const auto selected = images_->SelectPreparedFormat(allocation, available);
        if (selected.HasError())
            return Result<void>::Failure(selected.ErrorValue());
        if (std::ranges::find(available, selected.Value()) == available.end())
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        if (auto current = validate(); current.HasError())
            return current;
        if (auto created = CreateAllocation(owner.session, allocation.texture, allocation.role, selected.Value()); created.HasError())
            return created;
        const OpenXRSwapchainImageEnumeration enumeration{native_, dispatch_.enumerate};
        if (auto enumerated = images_->EnumeratePrepared(allocation, count_, enumeration); enumerated.HasError())
            return enumerated;
        if (auto current = validate(); current.HasError())
            return current;
        stagedReprojection_.emplace(allocation, owner.incarnation);
        phase_ = NativeSwapchainPhase::Prepared;
        return Result<void>::Success();
    }

    /** @copydoc OpenXRSwapchain::StageReprojection */
    Result<void> OpenXRSwapchain::StageReprojection(const NativeSessionPreparation &session,
                                                    const NativePreparedReprojectionSwapchain &allocation,
                                                    const PFN_xrGetInstanceProcAddr getProc) {
        if (auto thread = CheckThread(); thread.HasError())
            return thread;
        if (!getProc || phase_ != NativeSwapchainPhase::Empty || native_ != XR_NULL_HANDLE || !allocation.slot.IsValid() ||
            allocation.slot.generation == 0 || allocation.selection.attempt != session.activeAttempt ||
            !ValidReprojectionDescriptor(allocation.texture, allocation.role))
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        const auto owner = session_->BorrowPreparedSession(session);
        if (owner.HasError())
            return Result<void>::Failure(owner.ErrorValue());
        const auto offer = session_->DiscoverReprojection(session.activeAttempt);
        if (offer.HasError())
            return Result<void>::Failure(offer.ErrorValue());
        if (auto admitted = ValidateReprojectionTuple(allocation.texture, allocation.selection, offer.Value()); admitted.HasError())
            return admitted;
        if (auto device = images_->ValidatePrepared(allocation); device.HasError())
            return device;
        if (auto dispatch = Resolve(getProc, owner.Value().instance); dispatch.HasError())
            return dispatch;
        closing_ = false;
        lost_ = false;
        ownerLoss_ = NativeOwnerLoss::None;
        malformedAcquisition_ = false;
        try {
            auto prepared = PrepareReprojection(session, owner.Value(), allocation);
            if (prepared.HasError())
                if (auto rollback = Close(); rollback.HasError())
                    return Result<void>::Failure(rollback.ErrorValue());
            return prepared;
        } catch (...) {
            (void)Close();
            throw;
        }
    }

    /** @copydoc OpenXRSwapchain::AdoptReprojection */
    Result<void> OpenXRSwapchain::AdoptReprojection(const XRSessionId &session) {
        if (auto thread = CheckThread(); thread.HasError())
            return thread;
        if (phase_ != NativeSwapchainPhase::Prepared || !stagedReprojection_ || closing_ || lost_)
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        const auto owner = session_->Borrow(session);
        if (owner.HasError())
            return Result<void>::Failure(owner.ErrorValue());
        const auto &staged = *stagedReprojection_;
        if (owner.Value().incarnation != staged.incarnation)
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        const auto &allocation = staged.allocation;
        const NativeSwapchainRequest request{{session, allocation.slot},
                                             allocation.texture,
                                             allocation.role,
                                             NativeSwapchainFoveation::None,
                                             allocation.selection};
        if (auto admitted = AdmitReprojectionAllocation(request); admitted.HasError())
            return admitted;
        if (auto adopted = images_->AdoptPrepared(request); adopted.HasError())
            return adopted;
        const auto current = session_->Borrow(session);
        if (current.HasError())
            return Result<void>::Failure(current.ErrorValue());
        if (current.Value().incarnation != staged.incarnation)
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        request_ = request;
        lastTarget_ = request.target;
        releasedImage_ = {};
        stagedReprojection_.reset();
        phase_ = NativeSwapchainPhase::Available;
        return Result<void>::Success();
    }

    /** @copydoc OpenXRSwapchain::PrepareColorProjection */
    Result<void> OpenXRSwapchain::PrepareColorProjection(const NativeSessionPreparation &session, const NativeSessionBorrow &owner,
                                                         const Render::RenderTextureDescriptor &texture) {
        const auto validateOwner = [&]() -> Result<void> {
            const auto current = session_->BorrowPreparedSession(session);
            if (current.HasError())
                return Result<void>::Failure(current.ErrorValue());
            if (current.Value().incarnation != owner.incarnation)
                return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
            return Result<void>::Success();
        };
        const auto formats = ReadRuntimeFormats(owner.session);
        if (formats.HasError())
            return Result<void>::Failure(formats.ErrorValue());
        const auto available = std::span{formats.Value().entries}.first(formats.Value().count);
        const auto selected = images_->SelectPreparedColorFormat(texture, available);
        if (selected.HasError())
            return Result<void>::Failure(selected.ErrorValue());
        if (std::ranges::find(available, selected.Value()) == available.end())
            return Result<void>::Failure(MakeError(XRErrors::OperationUnsupported));
        if (auto current = validateOwner(); current.HasError())
            return current;
        if (auto created = CreateAllocation(owner.session, texture, NativeSwapchainRole::Color, selected.Value()); created.HasError())
            return created;
        const OpenXRSwapchainImageEnumeration enumeration{native_, dispatch_.enumerate};
        if (auto images = images_->EnumeratePreparedColor(texture, count_, enumeration); images.HasError())
            return images;
        if (auto current = validateOwner(); current.HasError())
            return current;
        stagedColorProjection_.emplace(texture, owner.incarnation);
        phase_ = NativeSwapchainPhase::Prepared;
        return Result<void>::Success();
    }

    /** @copydoc OpenXRSwapchain::AdoptColorProjection */
    Result<void> OpenXRSwapchain::AdoptColorProjection(const XRSwapchainTargetId &target) {
        if (auto thread = CheckThread(); thread.HasError())
            return thread;
        if (!target.IsValid() || phase_ != NativeSwapchainPhase::Prepared || !stagedColorProjection_ || closing_ || lost_)
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        if (lastTarget_.IsValid() && target.session == lastTarget_.session && target.slot.index == lastTarget_.slot.index &&
            target.slot.generation <= lastTarget_.slot.generation)
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        const auto owner = session_->Borrow(target.session);
        if (owner.HasError())
            return Result<void>::Failure(owner.ErrorValue());
        const auto incarnation = stagedColorProjection_->incarnation;
        if (owner.Value().incarnation != incarnation)
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        const NativeSwapchainRequest request{target, stagedColorProjection_->texture};
        if (auto adopted = images_->AdoptPrepared(request); adopted.HasError())
            return adopted;
        const auto current = session_->Borrow(target.session);
        if (current.HasError())
            return Result<void>::Failure(current.ErrorValue());
        if (current.Value().incarnation != incarnation)
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        request_ = request;
        lastTarget_ = target;
        releasedImage_ = {};
        stagedColorProjection_.reset();
        phase_ = NativeSwapchainPhase::Available;
        return Result<void>::Success();
    }

    /** @copydoc OpenXRSwapchain::StageColorProjection */
    Result<std::uint32_t> OpenXRSwapchain::StageColorProjection(const NativeSessionPreparation &session,
                                                                const Render::RenderTextureDescriptor &texture,
                                                                PFN_xrGetInstanceProcAddr getProc) {
        using Outcome = Result<std::uint32_t>;
        if (const auto lane = CheckThread(); lane.HasError())
            return Outcome::Failure(lane.ErrorValue());
        if (!getProc || native_ != XR_NULL_HANDLE || phase_ != NativeSwapchainPhase::Empty || !ValidStereoColorProjection(texture))
            return Outcome::Failure(MakeError(XRErrors::OperationIncompatible));
        const auto owner = session_->BorrowPreparedSession(session);
        if (owner.HasError())
            return Outcome::Failure(owner.ErrorValue());
        if (auto resolved = Resolve(getProc, owner.Value().instance); resolved.HasError())
            return Outcome::Failure(resolved.ErrorValue());
        closing_ = false;
        lost_ = false;
        ownerLoss_ = NativeOwnerLoss::None;
        malformedAcquisition_ = false;
        try {
            const auto prepared = PrepareColorProjection(session, owner.Value(), texture);
            if (prepared.HasValue())
                return Outcome::Success(count_);
            const auto rollback = Close();
            return Outcome::Failure(rollback.HasError() ? WithCause(prepared.ErrorValue(), rollback.ErrorValue()) : prepared.ErrorValue());
        } catch (...) {
            (void)Close();
            throw;
        }
    }

    Result<bool> OpenXRSwapchain::StageFixedProjection(const NativeSessionPreparation &session,
                                                       const Render::RenderTextureDescriptor texture, const std::int64_t format,
                                                       const std::array<Render::FramebufferExtent, 2> eyes,
                                                       PFN_xrGetInstanceProcAddr getProc) {
        using Staged = Result<bool>;
        if (auto thread = CheckThread(); thread.HasError())
            return Staged::Failure(thread.ErrorValue());
        if (!getProc || native_ != XR_NULL_HANDLE || phase_ != NativeSwapchainPhase::Empty || !ValidStereoColorProjection(texture))
            return Staged::Failure(MakeError(XRErrors::OperationIncompatible));
        const auto extension = session_->ReadExtensionAdmission(session.activeAttempt, XR_HTC_FOVEATION_EXTENSION_NAME);
        if (extension.HasError())
            return Staged::Failure(extension.ErrorValue());
        if (extension.Value().state != NativeExtensionState::Enabled)
            return Staged::Success(false);
        const auto owner = session_->BorrowPreparedSession(session);
        if (owner.HasError())
            return Staged::Failure(owner.ErrorValue());
        const auto &native = owner.Value();
        const auto validateOwner = [&]() -> Result<void> {
            const auto current = session_->BorrowPreparedSession(session);
            if (current.HasError())
                return Result<void>::Failure(current.ErrorValue());
            if (current.Value().incarnation != native.incarnation)
                return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
            return Result<void>::Success();
        };
        PFN_xrApplyFoveationHTC apply{};
        if (auto route = Load(getProc, native.instance, "xrApplyFoveationHTC", apply); route.HasError())
            return Staged::Success(false);
        if (auto resolved = Resolve(getProc, native.instance); resolved.HasError())
            return Staged::Failure(resolved.ErrorValue());
        std::array<XrSwapchainSubImage, 2> subImages{};
        for (std::uint32_t eye = 0; eye < eyes.size(); ++eye) {
            const auto extent = eyes[eye];
            constexpr auto maximum = static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max());
            if (!extent.IsValid() || extent.width > texture.extent.width || extent.height > texture.extent.height ||
                extent.width > maximum || extent.height > maximum)
                return Staged::Failure(MakeError(XRErrors::ExternalTargetInvalid));
            subImages[eye].imageRect.extent = {static_cast<std::int32_t>(extent.width), static_cast<std::int32_t>(extent.height)};
            subImages[eye].imageArrayIndex = eye;
        }
        const auto formats = ReadRuntimeFormats(native.session);
        if (formats.HasError())
            return Staged::Failure(formats.ErrorValue());
        if (const auto current = validateOwner(); current.HasError())
            return Staged::Failure(current.ErrorValue());
        const auto offered = std::span{formats.Value().entries}.first(formats.Value().count);
        if (std::ranges::find(offered, format) == offered.end())
            return Staged::Success(false);
        closing_ = false;
        lost_ = false;
        ownerLoss_ = NativeOwnerLoss::None;
        if (auto allocated = CreateAllocation(native.session, texture, NativeSwapchainRole::Color, format); allocated.HasError())
            return Staged::Failure(allocated.ErrorValue());
        if (const auto current = validateOwner(); current.HasError())
            return Staged::Failure(current.ErrorValue());
        for (auto &view : subImages)
            view.swapchain = native_;
        const XrFoveationApplyInfoHTC info{XR_TYPE_FOVEATION_APPLY_INFO_HTC, nullptr, XR_FOVEATION_MODE_FIXED_HTC,
                                           static_cast<std::uint32_t>(subImages.size()), subImages.data()};
        const auto applied = apply(native.session, &info);
        RecordOutcome(FoveationOutcome(applied));
        if (applied != XR_SUCCESS) {
            const auto closed = Close();
            if (closed.HasError())
                return Staged::Failure(closed.ErrorValue());
            if (!closed.Value() || FoveationSessionLost(applied))
                return Staged::Failure(NativeFailure("apply fixed foveation", applied));
        }
        // Ordinary projection fallback also needs the same live session after native rollback.
        if (const auto current = validateOwner(); current.HasError())
            return Staged::Failure(current.ErrorValue());
        if (applied != XR_SUCCESS)
            return Staged::Success(false);
        applyFoveation_ = apply;
        foveationExtents_ = eyes;
        stagedFixedProjection_.emplace(texture, native.incarnation);
        phase_ = NativeSwapchainPhase::Prepared;
        return Staged::Success(true);
    }

    Result<void> OpenXRSwapchain::AdoptFixedProjection(const XRSwapchainTargetId &target) {
        if (auto thread = CheckThread(); thread.HasError())
            return thread;
        if (!target.IsValid() || phase_ != NativeSwapchainPhase::Prepared || !stagedFixedProjection_ || closing_ || lost_)
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        const auto owner = session_->Borrow(target.session);
        if (owner.HasError())
            return Result<void>::Failure(owner.ErrorValue());
        if (owner.Value().incarnation != stagedFixedProjection_->incarnation)
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));

        // HTC modifies peripheral density inside the runtime. The renderer still imports ordinary stereo color views.
        const NativeSwapchainRequest request{target, stagedFixedProjection_->texture};
        request_ = request;
        lastTarget_ = target;
        if (auto device = images_->Validate(request); device.HasError())
            return device;
        const OpenXRSwapchainImageEnumeration enumeration{native_, dispatch_.enumerate};
        if (auto images = images_->Enumerate(request, count_, enumeration); images.HasError())
            return images;
        if (auto current = session_->Validate(target.session); current.HasError())
            return current;
        stagedFixedProjection_.reset();
        phase_ = NativeSwapchainPhase::Available;
        return Result<void>::Success();
    }

    /** @copydoc OpenXRSwapchain::SetProjectionFoveation */
    Result<void> OpenXRSwapchain::SetProjectionFoveation(const std::optional<std::array<Math::Vec2, 2>> centers) {
        using Outcome = Result<void>;
        if (auto current = CheckCurrent(); current.HasError())
            return current;
        if (phase_ != NativeSwapchainPhase::Available || !applyFoveation_)
            return Outcome::Failure(MakeError(XRErrors::OperationIncompatible));
        if (foveationState_ == FoveationState::Applying || (centers && foveationState_ == FoveationState::RestoreRequired))
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        if (!centers && foveationState_ == FoveationState::Fixed)
            return Outcome::Success();
        if (centers && !std::ranges::all_of(*centers, [](const auto &point) {
            return std::abs(point.x) <= 1.0F && std::abs(point.y) <= 1.0F;
        }))
            return Outcome::Failure(MakeError(XRErrors::OperationInvalid));
        const auto owner = session_->Borrow(request_.target.session);
        if (owner.HasError())
            return Outcome::Failure(owner.ErrorValue());
        std::array<XrSwapchainSubImage, 2> subImages{};
        std::array<XrFoveationConfigurationHTC, 2> configurations{};
        for (std::uint32_t eye = 0; eye < subImages.size(); ++eye) {
            const auto &extent = foveationExtents_[eye];
            subImages[eye] = {native_, {{0, 0}, {static_cast<std::int32_t>(extent.width), static_cast<std::int32_t>(extent.height)}}, eye};
            if (centers) {
                const auto &point = (*centers)[eye];
                configurations[eye] = {XR_FOVEATION_LEVEL_LOW_HTC, 40.0F, {point.x, point.y}};
            }
        }
        const auto count = static_cast<std::uint32_t>(subImages.size());
        const XrFoveationCustomModeInfoHTC custom{XR_TYPE_FOVEATION_CUSTOM_MODE_INFO_HTC, nullptr, count, configurations.data()};
        const XrFoveationApplyInfoHTC info{XR_TYPE_FOVEATION_APPLY_INFO_HTC, centers ? &custom : nullptr,
                                           centers ? XR_FOVEATION_MODE_CUSTOM_HTC : XR_FOVEATION_MODE_FIXED_HTC, count, subImages.data()};
        // A failed native update may have changed runtime state. Keep rollback debt until fixed is positively restored.
        foveationState_ = FoveationState::Applying;
        const auto applied = applyFoveation_(owner.Value().session, &info);
        RecordOutcome(FoveationOutcome(applied));
        foveationState_ = FoveationState::RestoreRequired;
        if (FoveationSessionLost(applied)) {
            // The loss result can precede its event. Fence the available target until explicit teardown.
            lost_ = true;
            releasedImage_ = {};
        }
        if (applied != XR_SUCCESS)
            return Outcome::Failure(NativeFailure("update gaze foveation", applied));
        if (auto current = CheckCurrent(); current.HasError())
            return current;
        foveationState_ = centers ? FoveationState::Custom : FoveationState::Fixed;
        return Outcome::Success();
    }

    /** @copydoc OpenXRSwapchain::AdmitCreate */
    Result<NativeSessionBorrow> OpenXRSwapchain::AdmitCreate(const NativeSwapchainRequest &request) const {
        using Outcome = Result<NativeSessionBorrow>;
        if (native_ != XR_NULL_HANDLE || !ValidRequest(request))
            return Outcome::Failure(MakeError(XRErrors::OperationInvalid));
        if (lastTarget_.IsValid() && request.target.session == lastTarget_.session && request.target.slot.index == lastTarget_.slot.index &&
            request.target.slot.generation <= lastTarget_.slot.generation)
            return Outcome::Failure(MakeError(XRErrors::IdentityStale));
        auto session = session_->Borrow(request.target.session);
        if (session.HasError())
            return session;
        if (request.role == NativeSwapchainRole::Depth && !session_->HasExtension("XR_KHR_composition_layer_depth"))
            return Outcome::Failure(
                MakeError(XRErrors::OperationUnsupported, "Projection depth requires negotiated XR_KHR_composition_layer_depth."));
        if (request.reprojection) {
            if (auto synthesis = AdmitReprojectionAllocation(request); synthesis.HasError())
                return Outcome::Failure(std::move(synthesis).ErrorValue());
        }
        if (auto device = images_->Validate(request); device.HasError())
            return Outcome::Failure(std::move(device).ErrorValue());
        return session;
    }

    /** @copydoc OpenXRSwapchain::Acquire */
    Result<void> OpenXRSwapchain::Acquire() {
        if (auto current = CheckCurrent(); current.HasError())
            return current;
        if (phase_ != NativeSwapchainPhase::Available)
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        if (foveationState_ == FoveationState::Applying || foveationState_ == FoveationState::RestoreRequired)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable, "Confirm fixed foveation before acquiring an image."));
        if (generation_ == std::numeric_limits<std::uint32_t>::max())
            return Result<void>::Failure(MakeError(XRErrors::CapacityExceeded));
        const XrSwapchainImageAcquireInfo info{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        const XrResult result = dispatch_.acquire(native_, &info, &index_);
        if (result != XR_SUCCESS && result != XR_SESSION_LOSS_PENDING)
            return Result<void>::Failure(
                RecordImageFailure(NativeSwapchainMetricOutcome::AcquireFailed, "acquire swapchain image", result));
        releasedImage_ = {};
        phase_ = NativeSwapchainPhase::Acquired;
        if (result == XR_SESSION_LOSS_PENDING)
            return Result<void>::Failure(
                RecordPendingSessionLoss(NativeSwapchainMetricOutcome::AcquireLossPending, "acquire swapchain image"));
        RecordOutcome(NativeSwapchainMetricOutcome::AcquireCompleted);
        ++generation_;
        malformedAcquisition_ = index_ >= count_;
        if (malformedAcquisition_)
            return Result<void>::Failure(MakeError(XRErrors::OperationInvalid, "Runtime returned an out-of-bounds swapchain image."));
        // The native acquisition remains owed even when the owner cannot publish its image generation.
        if (auto current = CheckCurrent(); current.HasError()) {
            closing_ = true;
            return current;
        }
        acquisition_.image = {request_.target, {.index = index_, .generation = generation_}};
        return Result<void>::Success();
    }

    /** @copydoc OpenXRSwapchain::Wait */
    Result<bool> OpenXRSwapchain::Wait(const XrDuration timeout) {
        if (auto thread = CheckThread(); thread.HasError())
            return Result<bool>::Failure(thread.ErrorValue());
        if (phase_ != NativeSwapchainPhase::Acquired || lost_ || imageProtocolFault_ || timeout < 0 || timeout > MaximumWait)
            return Result<bool>::Failure(MakeError(XRErrors::OperationInvalid));
        const XrSwapchainImageWaitInfo info{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO, nullptr, timeout};
        const XrResult result = dispatch_.wait(native_, &info);
        if (result == XR_TIMEOUT_EXPIRED) {
            RecordOutcome(NativeSwapchainMetricOutcome::WaitTimeout);
            return Result<bool>::Success(false);
        }
        if (result == XR_SESSION_LOSS_PENDING)
            return Result<bool>::Failure(RecordPendingSessionLoss(NativeSwapchainMetricOutcome::WaitLossPending, "wait swapchain image"));
        if (result != XR_SUCCESS)
            return Result<bool>::Failure(RecordImageFailure(NativeSwapchainMetricOutcome::WaitFailed, "wait swapchain image", result));
        RecordOutcome(NativeSwapchainMetricOutcome::WaitReady);
        phase_ = NativeSwapchainPhase::Ready;
        if (!closing_) {
            if (auto current = CheckCurrent(); current.HasError()) {
                // A finished native wait can still be released after render admission is withdrawn.
                closing_ = true;
                return Result<bool>::Failure(std::move(current).ErrorValue());
            }
        }
        return Result<bool>::Success(true);
    }

    /** @copydoc OpenXRSwapchain::Import */
    Result<NativeSwapchainAcquisition> OpenXRSwapchain::Import() {
        using Outcome = Result<NativeSwapchainAcquisition>;
        if (auto current = CheckCurrent(); current.HasError())
            return Outcome::Failure(current.ErrorValue());
        if (phase_ != NativeSwapchainPhase::Ready || malformedAcquisition_)
            return Outcome::Failure(MakeError(XRErrors::OperationIncompatible));
        auto imported = images_->Import(request_, acquisition_.image, index_);
        if (imported.HasError())
            return Outcome::Failure(imported.ErrorValue());
        if (!imported.Value().IsValid()) {
            // No renderer handle can be retired. Keep the ready image for native release only.
            closing_ = true;
            return Outcome::Failure(MakeError(XRErrors::OperationInvalid, "Renderer returned an invalid external registration."));
        }
        // A valid registration must be returned even if admission was revoked inside the adapter.
        acquisition_.texture = imported.Value();
        phase_ = NativeSwapchainPhase::Imported;
        auto current = Current();
        if (current.HasError())
            closing_ = true;
        return current;
    }

    /** @copydoc OpenXRSwapchain::Current */
    Result<NativeSwapchainAcquisition> OpenXRSwapchain::Current() const {
        if (auto current = CheckCurrent(); current.HasError())
            return Result<NativeSwapchainAcquisition>::Failure(current.ErrorValue());
        if (phase_ != NativeSwapchainPhase::Imported)
            return Result<NativeSwapchainAcquisition>::Failure(MakeError(XRErrors::OperationUnavailable));
        return Result<NativeSwapchainAcquisition>::Success(acquisition_);
    }

    /** @copydoc OpenXRSwapchain::CurrentReprojection */
    Result<NativeReprojectionAcquisition> OpenXRSwapchain::CurrentReprojection() const {
        using Outcome = Result<NativeReprojectionAcquisition>;
        const auto current = Current();
        if (current.HasError())
            return Outcome::Failure(current.ErrorValue());
        if (!IsReprojectionSwapchain(request_.role))
            return Outcome::Failure(MakeError(XRErrors::OperationIncompatible));
        const auto &acquisition = current.Value();
        const auto kind = request_.role == NativeSwapchainRole::Motion ? XRReprojectionImageKind::Motion : XRReprojectionImageKind::Depth;
        return Outcome::Success({{acquisition.image, kind, request_.texture}, acquisition.texture, request_.reprojection->eyeExtents});
    }

    /** @copydoc OpenXRSwapchain::ReleaseReady */
    Result<bool> OpenXRSwapchain::ReleaseReady() {
        XrResult result = XR_SUCCESS;
        if (!lost_ && !imageProtocolFault_) {
            const XrSwapchainImageReleaseInfo info{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
            result = dispatch_.release(native_, &info);
            if (result != XR_SUCCESS && result != XR_SESSION_LOSS_PENDING)
                return Result<bool>::Failure(
                    RecordImageFailure(NativeSwapchainMetricOutcome::ReleaseFailed, "release swapchain image", result));
            if (result == XR_SUCCESS)
                RecordOutcome(NativeSwapchainMetricOutcome::ReleaseCompleted);
        }
        // Ready images can be returned without import on an aborted frame. Only a completed
        // renderer retirement can issue a receipt for compositor submission.
        const bool rendererRetired = phase_ == NativeSwapchainPhase::Retiring;
        const auto released = acquisition_.image;
        releasedImage_ = {};
        acquisition_ = {};
        retireRequested_ = false;
        phase_ = NativeSwapchainPhase::Available;
        if (result == XR_SESSION_LOSS_PENDING)
            return Result<bool>::Failure(
                RecordPendingSessionLoss(NativeSwapchainMetricOutcome::ReleaseLossPending, "release swapchain image"));
        // Confirm cleanup independently of whether this release can authorize compositor submission.
        if (rendererRetired && released.IsValid() && CheckCurrent().HasValue() && phase_ == NativeSwapchainPhase::Available &&
            request_.target == released.target && generation_ == released.slot.generation)
            releasedImage_ = released;
        return Result<bool>::Success(true);
    }

    /** @copydoc OpenXRSwapchain::PollRelease */
    Result<bool> OpenXRSwapchain::PollRelease() {
        return ProgressImageRetirement(false);
    }

    /** @copydoc OpenXRSwapchain::ProgressImageRetirement */
    Result<bool> OpenXRSwapchain::ProgressImageRetirement(const bool closing) {
        if (auto thread = CheckThread(); thread.HasError())
            return Result<bool>::Failure(thread.ErrorValue());
        using enum NativeSwapchainPhase;
        if (phase_ != Acquired && phase_ != Ready && phase_ != Imported && phase_ != Retiring)
            return Result<bool>::Failure(MakeError(XRErrors::OperationIncompatible));
        if (imageProtocolFault_ && !closing)
            return Result<bool>::Failure(MakeError(XRErrors::OperationUnavailable));
        if (phase_ == Acquired && !lost_ && !imageProtocolFault_)
            return Result<bool>::Failure(MakeError(XRErrors::OperationUnavailable, "Wait must complete before native release."));
        if (phase_ == Imported) {
            // Revoke retained plans before calling out; a failed retirement remains retryable but unpublishable.
            phase_ = Retiring;
            if (const auto retired = images_->Retire(acquisition_.texture); retired.HasError()) {
                retireRequested_ = false;
                return Result<bool>::Failure(retired.ErrorValue());
            }
            retireRequested_ = true;
        }
        if (phase_ == Retiring) {
            if (!retireRequested_) {
                if (const auto retired = images_->Retire(acquisition_.texture); retired.HasError())
                    return Result<bool>::Failure(retired.ErrorValue());
                retireRequested_ = true;
            }
            const auto complete = images_->RetirementComplete(acquisition_.texture);
            if (complete.HasError())
                return Result<bool>::Failure(complete.ErrorValue());
            if (!complete.Value())
                return Result<bool>::Success(false);
        }
        return ReleaseReady();
    }

    /** @copydoc OpenXRSwapchain::FinishClose */
    Result<bool> OpenXRSwapchain::FinishClose() {
        if (auto reset = images_->Reset(); reset.HasError())
            return Result<bool>::Failure(reset.ErrorValue());
        phase_ = NativeSwapchainPhase::Closing;
        if (native_ != XR_NULL_HANDLE) {
            const XrResult result = dispatch_.destroy(native_);
            if (result != XR_SUCCESS)
                return Result<bool>::Failure(NativeFailure("destroy swapchain", result));
            native_ = XR_NULL_HANDLE;
        }
        count_ = 0;
        stagedReprojection_.reset();
        stagedColorProjection_.reset();
        stagedFixedProjection_.reset();
        applyFoveation_ = nullptr;
        foveationExtents_ = {};
        foveationState_ = FoveationState::Fixed;
        imageProtocolFault_ = false;
        phase_ = NativeSwapchainPhase::Empty;
        return Result<bool>::Success(true);
    }

    /** @copydoc OpenXRSwapchain::Close */
    Result<bool> OpenXRSwapchain::Close() {
        using enum NativeSwapchainPhase;
        if (auto thread = CheckThread(); thread.HasError())
            return Result<bool>::Failure(thread.ErrorValue());
        closing_ = true;
        if (foveationState_ == FoveationState::Applying)
            return Result<bool>::Success(false);
        if (phase_ == Acquired && !lost_ && !imageProtocolFault_) {
            auto waited = Wait(0);
            if (waited.HasError() || !waited.Value())
                return waited;
        }
        if (phase_ == Acquired || phase_ == Ready || phase_ == Imported || phase_ == Retiring) {
            auto released = ProgressImageRetirement(true);
            if (released.HasError() || !released.Value())
                return released;
        }
        return FinishClose();
    }

    /** @copydoc OpenXRSwapchain::CloseAfterSessionLoss */
    Result<bool> OpenXRSwapchain::CloseAfterSessionLoss(const XRSessionId &owner) {
        if (auto thread = CheckThread(); thread.HasError())
            return Result<bool>::Failure(thread.ErrorValue());
        if (!owner.IsValid() || owner != request_.target.session)
            return Result<bool>::Failure(MakeError(XRErrors::IdentityStale));
        lost_ = true;
        releasedImage_ = {};
        return Close();
    }

    /** @copydoc OpenXRSwapchain::ValidateAcquisition */
    Result<void> OpenXRSwapchain::ValidateAcquisition(const XRSwapchainImageId &image) const {
        if (auto current = CheckCurrent(); current.HasError())
            return current;
        if ((phase_ != NativeSwapchainPhase::Ready && phase_ != NativeSwapchainPhase::Imported) || malformedAcquisition_ ||
            image != acquisition_.image)
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        return Result<void>::Success();
    }

    /** @copydoc OpenXRSwapchain::BorrowReleased */
    Result<NativeReleasedSwapchainImage> OpenXRSwapchain::BorrowReleased(const XRSwapchainImageId &image) const {
        using Outcome = Result<NativeReleasedSwapchainImage>;
        if (auto current = CheckCurrent(); current.HasError())
            return Outcome::Failure(current.ErrorValue());
        if (!image.IsValid() || image != releasedImage_ || phase_ != NativeSwapchainPhase::Available)
            return Outcome::Failure(MakeError(XRErrors::IdentityStale));
        return Outcome::Success({native_, request_});
    }

    /** @copydoc OpenXRSwapchain::RetainedOwnerLoss */
    NativeOwnerLoss OpenXRSwapchain::RetainedOwnerLoss() const noexcept {
        return thread_ == std::this_thread::get_id() ? ownerLoss_ : NativeOwnerLoss::None;
    }

    /** @copydoc OpenXRSwapchain::Phase */
    NativeSwapchainPhase OpenXRSwapchain::Phase() const noexcept {
        return phase_;
    }
}  // namespace Horo::XR::OpenXRInternal
