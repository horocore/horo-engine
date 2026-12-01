#include "ViewportInteractionController.h"

#include "Horo/Editor/EditorSettingsService.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"

namespace Horo::Editor {
    namespace {
        /** @brief Translates the gizmo's detached gesture at the workspace dispatch boundary. */
        void EmitTransformIntent(const TransformGizmoIntent &intent, EditorWorkspaceViewCommandData &command) {
            switch (intent.action) {
                case TransformGizmoAction::None:
                    return;
                case TransformGizmoAction::Cancel:
                    command.command = EditorWorkspaceViewCommand::CancelObjectTransformPreview;
                    return;
                case TransformGizmoAction::Preview:
                    command.command = EditorWorkspaceViewCommand::PreviewObjectTransform;
                    break;
                case TransformGizmoAction::Commit:
                    command.command = EditorWorkspaceViewCommand::CommitObjectTransform;
                    break;
            }
            command.objectPayload = intent.object;
            command.transformPayload = intent.transform;
        }

        /** @brief Projects a viewport navigation intent into the existing workspace dispatch payload. */
        void EmitViewportNavigationIntent(const ViewportNavigationIntent &intent, EditorWorkspaceViewCommandData &command) {
            if (const auto *focus = std::get_if<ViewportFocusSelection>(&intent)) {
                command.command = EditorWorkspaceViewCommand::FocusViewportSelection;
                command.floatPayload = focus->aspect;
            } else if (const auto *navigation = std::get_if<EditorViewportNavigationDelta>(&intent)) {
                command.command = EditorWorkspaceViewCommand::NavigateViewport;
                command.viewportNavigationPayload = *navigation;
            } else if (const auto *pick = std::get_if<ViewportPickRequest>(&intent)) {
                command.command = EditorWorkspaceViewCommand::PickViewport;
                command.viewportPickPayload = *pick;
            }
        }
    }  // namespace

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

    bool ViewportInteractionController::ConsumePendingCancellation(EditorWorkspaceViewCommandData &command) noexcept {
        if (colliders_.ConsumePendingCancellation())
            return true;
        if (!gizmo_.ConsumePendingCancellation())
            return false;
        command.command = EditorWorkspaceViewCommand::CancelObjectTransformPreview;
        return true;
    }

    /** @copydoc ViewportInteractionController::CancelForUnavailableSurface */
    void ViewportInteractionController::CancelForUnavailableSurface(EditorWorkspaceViewCommandData &command) noexcept {
        capture_.Cancel(Input::CaptureCancellationReason::Explicit);
        OnViewportCaptureCancelled(Input::CaptureCancellationReason::Explicit);
        static_cast<void>(ConsumePendingCancellation(command));
    }

    /** @copydoc ViewportInteractionController::CancelContribution */
    void ViewportInteractionController::CancelContribution() noexcept {
        capture_.Cancel(Input::CaptureCancellationReason::Explicit);
    }

    void ViewportInteractionController::Draw(const ViewportInteractionDrawContext &context) {
        const Input::InputRouter *router = capture_.Router();
        if (router == nullptr || capture_.WorkspaceContext() == nullptr)
            return;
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
        if (colliders_.Draw(context.drawList, {gizmoContext, context.view, context.command}, capture_, context.gui))
            return;
        if (context.view.selectedColliders.empty() && gizmo_.Draw(context.drawList, gizmoContext, capture_)) {
            EmitTransformIntent(transform, context.command);
            return;
        }
        const auto &settings = context.gui.settings.settings;
        const auto intent = navigation_.Update(
            ViewportNavigationUpdateContext{
                .origin = {context.origin.x, context.origin.y},
                .width = context.width,
                .height = context.height,
                .hovered = context.hovered,
                .input = input,
                .camera = context.view.transform.viewportCamera,
                .preferences = {settings.orbitSensitivity, settings.panSensitivity, settings.invertOrbitY},
                .hasSelectionBounds = context.view.hasSelectionBounds,
                .deltaSeconds = context.deltaSeconds,
                .depthRange = context.depthRange,
            },
            capture_);
        if (navigation_.IsActive())
            ImGui::SetMouseCursor(ImGuiMouseCursor_None);
        EmitViewportNavigationIntent(intent, context.command);
    }

    void ViewportInteractionController::OnViewportCaptureCancelled(const Input::CaptureCancellationReason) noexcept {
        navigation_.Reset();
        gizmo_.OnCaptureCancelled();
        colliders_.OnCaptureCancelled();
    }
}  // namespace Horo::Editor
