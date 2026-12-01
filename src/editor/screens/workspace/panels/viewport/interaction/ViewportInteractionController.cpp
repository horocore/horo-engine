#include "ViewportInteractionController.h"

#include <utility>

namespace Horo::Editor {
    ViewportInteractionController::ViewportInteractionController() noexcept : capture_(*this) {}

    void ViewportInteractionController::Attach(Input::InputRouter &router, Input::InputContextToken &workspaceContext) noexcept {
        capture_.Attach(router, workspaceContext);
    }

    void ViewportInteractionController::Detach() noexcept {
        capture_.Detach();
        navigation_.Reset();
        gizmo_.Reset();
        colliders_.Reset();
    }

    bool ViewportInteractionController::IsActive() const noexcept {
        return navigation_.IsActive() || gizmo_.IsActive() || colliders_.IsActive();
    }

    /** @copydoc ViewportInteractionController::ConsumePendingCancellation */
    ViewportInteractionCancellation ViewportInteractionController::ConsumePendingCancellation() noexcept {
        if (colliders_.ConsumePendingCancellation())
            return ViewportInteractionCancellation::ColliderPreview;
        if (gizmo_.ConsumePendingCancellation())
            return ViewportInteractionCancellation::ObjectTransformPreview;
        return ViewportInteractionCancellation::None;
    }

    /** @copydoc ViewportInteractionController::CancelForUnavailableSurface */
    ViewportInteractionCancellation ViewportInteractionController::CancelForUnavailableSurface() noexcept {
        capture_.Cancel(Input::CaptureCancellationReason::Explicit);
        OnViewportCaptureCancelled(Input::CaptureCancellationReason::Explicit);
        return ConsumePendingCancellation();
    }

    /** @copydoc ViewportInteractionController::CancelContribution */
    void ViewportInteractionController::CancelContribution() noexcept {
        capture_.Cancel(Input::CaptureCancellationReason::Explicit);
    }

    /** @copydoc ViewportInteractionController::Draw */
    ViewportInteractionIntent ViewportInteractionController::Draw(const ViewportInteractionDrawContext &context) {
        const Input::InputRouter *router = capture_.Router();
        if (router == nullptr || capture_.WorkspaceContext() == nullptr)
            return {};
        const Input::RawInputSnapshot &input = router->Snapshot();
        TransformGizmoIntent transform;
        const TransformGizmoDrawContext gizmoContext{
                .origin = context.origin,
                .width = context.width,
                .height = context.height,
                .hovered = context.hovered,
                .input = input,
                .viewModel = context.view.transform,
                .intent = transform,
                .contributedAxis = context.contributedAxis,
                .depthRange = context.depthRange,
        };
        std::optional<ColliderViewportIntent> collider;
        if (colliders_.Draw(context.drawList, {gizmoContext, context.view, collider}, capture_, context.localization))
            return collider ? ViewportInteractionIntent{std::move(*collider)} : ViewportInteractionIntent{};
        if (context.view.selectedColliders.empty() && gizmo_.Draw(context.drawList, gizmoContext, capture_))
            return transform;
        auto intent = navigation_.Update(
            ViewportNavigationUpdateContext{
                .origin = {context.origin.x, context.origin.y},
                .width = context.width,
                .height = context.height,
                .hovered = context.hovered,
                .input = input,
                .camera = context.view.transform.viewportCamera,
                .preferences = context.navigationPreferences,
                .hasSelectionBounds = context.view.hasSelectionBounds,
                .deltaSeconds = context.deltaSeconds,
                .depthRange = context.depthRange,
            },
            capture_);
        if (navigation_.IsActive())
            ImGui::SetMouseCursor(ImGuiMouseCursor_None);
        return intent;
    }

    void ViewportInteractionController::OnViewportCaptureCancelled(const Input::CaptureCancellationReason) noexcept {
        navigation_.Reset();
        gizmo_.OnCaptureCancelled();
        colliders_.OnCaptureCancelled();
    }
}  // namespace Horo::Editor
