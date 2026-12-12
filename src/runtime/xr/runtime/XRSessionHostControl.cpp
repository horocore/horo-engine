#include "host/XRSessionHostControl.h"

#include "Horo/XR/XRErrors.h"
#include "Horo/XR/XRSessionErrors.h"

#include <utility>

namespace Horo::XR::RuntimeInternal {
    /** @copydoc XRSessionHostControl::Retire */
    Result<void> XRSessionHostControl::Retire(XRSessionLifecycle &sessions, XRFrameLifecycle &frames,
                                              const IXRSessionRetirementResources &resources, const XRSessionId &session) {
        if (!sessions.IsOwnerThread())
            return Result<void>::Failure(MakeError(XRSessionErrors::WrongThread));
        if (!session.IsValid())
            return Result<void>::Failure(MakeError(XRErrors::IdentityInvalid));
        if (sessions.resourceTransition_ || sessions.resources_ != &resources || frames.sessions_ != &sessions)
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        if (sessions.destroyed_ || frames.shutdown_)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));
        if (sessions.ownedSession_ != session)
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        if (const auto state = sessions.snapshot_.state; state == XRSessionState::Running || state == XRSessionState::Visible ||
                                                         state == XRSessionState::Focused || frames.current_.phase != XRFramePhase::Idle)
            return Result<void>::Failure(MakeError(XRSessionErrors::TransitionInvalid));
        const XRSessionLifecycle::ResourceTransition transition{sessions};
        auto completed = Result<bool>::Success(false);
        try {
            completed = resources.RetirementComplete(sessions.ownedSession_);
        } catch (...) {
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable,
                                                   "XR session retirement could not be confirmed. Retry cleanup for the same owner."));
        }
        if (completed.HasError())
            return Result<void>::Failure(completed.ErrorValue());
        if (!completed.Value() || sessions.destroyed_)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));

        // Physical cleanup has already succeeded. These callbacks only retire exact-owner bookkeeping.
        const auto outgoing = std::exchange(sessions.ownedSession_, {});
        sessions.snapshot_ = {};
        sessions.acceptedPlan_.reset();
        sessions.Retire(outgoing);
        frames.ResetAfterQuiescence();
        return Result<void>::Success();
    }
}  // namespace Horo::XR::RuntimeInternal
