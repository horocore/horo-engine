#include "host/OpenXRNativeSession.h"

namespace Horo::XR::OpenXRInternal {
    namespace {
        /** @brief Prevents recursive native destruction; failure returns with the owner eligible for explicit retry. */
        class RetirementOperation final {
        public:
            explicit RetirementOperation(bool &active) noexcept : active_(active) {
                active = true;
            }

            ~RetirementOperation() {
                active_ = false;
            }

            RetirementOperation(const RetirementOperation &) = delete;
            RetirementOperation &operator=(const RetirementOperation &) = delete;

        private:
            bool &active_;
        };
    }  // namespace

    /** @copydoc OpenXRNativeSession::DestroySession */
    Result<void> OpenXRNativeSession::DestroySession() {
        RevokePlaneObservations();
        const auto passthrough = RetirePassthrough();
        const auto light = RetireLightEstimation();
        const auto anchors = RetireSpatialAnchors(XRAnchorWithdrawal::ProviderStopped);
        if (passthrough.HasError())
            return passthrough;
        if (light.HasError())
            return light;
        if (anchors.HasError())
            return anchors;
        if (session_ != XR_NULL_HANDLE) {
            if (!dispatch_.destroySession)
                return Result<void>::Failure(MakeError(XRErrors::LoaderIncompatible, "Native session has no retirement dispatch"));
            const auto result = dispatch_.destroySession(session_);
            if (result != XR_SUCCESS)
                return Result<void>::Failure(NativeFailure("xrDestroySession", result));
            session_ = XR_NULL_HANDLE;
        }
        if (graphicsPrepared_) {
            graphics_->Release();
            graphicsPrepared_ = false;
        }
        return Result<void>::Success();
    }

    /** @copydoc OpenXRNativeSession::Close */
    Result<void> OpenXRNativeSession::Close() {
        if (controlThread_ != std::this_thread::get_id())
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible, "XR native owner requires its control thread"));
        if (retirementCall_ || registeringProvider_ || validatingOwner_ || lightCall_ || passthroughCall_ || anchorCall_)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable, "A native call or retirement is in progress"));
        const RetirementOperation operation{retirementCall_};
        if (discovery_)
            discovery_->phase = DiscoveryPhase::Retiring;
        owner_ = {};
        featureProviders_ = {};
        preparing_ = {};
        retainedPreflight_.reset();
        retainedPlan_.reset();
        if (auto retired = DestroySession(); retired.HasError())
            return retired;
        if (instance_ != XR_NULL_HANDLE) {
            if (!dispatch_.destroyInstance)
                return Result<void>::Failure(MakeError(XRErrors::LoaderIncompatible, "Native instance has no retirement dispatch"));
            const auto result = dispatch_.destroyInstance(instance_);
            if (result != XR_SUCCESS)
                return Result<void>::Failure(NativeFailure("xrDestroyInstance", result));
            instance_ = XR_NULL_HANDLE;
        }
        system_ = XR_NULL_SYSTEM_ID;
        discovery_.reset();
        return Result<void>::Success();
    }

    /** @copydoc OpenXRNativeSession::RetireSession */
    Result<void> OpenXRNativeSession::RetireSession() {
        using enum Horo::XR::OpenXRInternal::OpenXRNativeSession::DiscoveryPhase;
        if (controlThread_ != std::this_thread::get_id())
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        if (retirementCall_ || registeringProvider_ || validatingOwner_ || lightCall_ || passthroughCall_ || anchorCall_ || !discovery_ ||
            discovery_->phase == Retiring || discovery_->phase == Preparing || discovery_->phase == PreparingSession)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));
        const RetirementOperation operation{retirementCall_};
        discovery_->phase = RetiringSession;
        owner_ = {};
        featureProviders_ = {};
        preparing_ = {};
        retainedPreflight_.reset();
        retainedPlan_.reset();
        if (auto retired = DestroySession(); retired.HasError())
            return retired;
        discovery_->phase = Prepared;
        return Result<void>::Success();
    }
}  // namespace Horo::XR::OpenXRInternal
