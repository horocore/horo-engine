#include "ColliderGizmoController.h"

#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "editor/renderer/EditorViewportProjection.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/panels/viewport/interaction/ViewportInteractionCapture.h"

#include <algorithm>

namespace Horo::Editor {
    namespace {
        /** @brief Restrict frame-hot guides to the selected body/contributor or explicit child selection. */
        bool GuideSelected(const ViewportInteractionView &view, const ColliderPresentation &collider) {
            if (!view.selectedColliders.empty())
                return std::ranges::find(view.selectedColliders, collider.target) != view.selectedColliders.end();
            return view.primarySelection &&
                   (collider.target.object == *view.primarySelection || collider.body.object.value == view.primarySelection->value);
        }

        /** @brief Project one guide endpoint using the active backend's clip convention and logical viewport bounds. */
        std::optional<Math::Vec2> ProjectGuidePoint(const TransformGizmoDrawContext &context, const Math::Vec3 point) {
            const auto projected =
                ProjectEditorViewportPoint(context.viewModel.viewportCamera, point, context.width / context.height, context.depthRange);
            if (projected.HasError() || !projected.Value())
                return std::nullopt;
            const auto pixels =
                MapEditorViewportPointToPixels(*projected.Value(), {context.origin.x, context.origin.y}, {context.width, context.height});
            return pixels.HasValue() ? std::optional{pixels.Value()} : std::nullopt;
        }

        /** @brief Draw a fixed world wireframe, omitting segments whose endpoints cannot be projected. */
        void DrawGuideWire(ImDrawList &drawList, const TransformGizmoDrawContext &context, const ColliderWireframe &wire,
                           const bool selected) {
            const ImU32 color = Theme::U32(selected ? Theme::Accent() : Theme::Muted());
            for (std::size_t index = 0; index < wire.count; ++index) {
                const auto first = ProjectGuidePoint(context, wire.segments[index].first);
                const auto second = ProjectGuidePoint(context, wire.segments[index].second);
                if (first && second)
                    drawList.AddLine({first->x, first->y}, {second->x, second->y}, color, selected ? 2.0F : 1.0F);
            }
        }
    }  // namespace

    /** @copydoc ColliderGizmoController::Reset */
    void ColliderGizmoController::Reset() noexcept {
        gizmo_.Reset();
        baseline_.clear();
        preview_.clear();
        request_.reset();
        diagnostic_.reset();
    }

    /** @copydoc ColliderGizmoController::OnCaptureCancelled */
    void ColliderGizmoController::OnCaptureCancelled() noexcept {
        gizmo_.OnCaptureCancelled();
        baseline_.clear();
        preview_.clear();
        request_.reset();
        diagnostic_.reset();
    }

    /** @copydoc ColliderGizmoController::IsActive */
    bool ColliderGizmoController::IsActive() const noexcept {
        return gizmo_.IsActive();
    }

    /** @copydoc ColliderGizmoController::ConsumePendingCancellation */
    bool ColliderGizmoController::ConsumePendingCancellation() noexcept {
        return gizmo_.ConsumePendingCancellation();
    }

    /** @copydoc ColliderGizmoController::Adapt */
    TransformGizmoView ColliderGizmoController::Adapt(const TransformGizmoView &view, const ColliderPresentation &primary) const {
        TransformGizmoView adapted{
            .viewportCamera = view.viewportCamera,
            .activeTransformTool = view.activeTransformTool,
            .activeTransformSpace = view.activeTransformSpace,
            .target = TransformGizmoTarget{primary.target.object, primary.localTransform, !primary.editable},
            .primarySelectionWorldTransform = Math::Multiply(primary.bodyToWorld, primary.localTransform.ToMatrix()),
            .primarySelectionPreviewWorldTransform = std::nullopt,
            .primarySelectionParentWorldTransform = primary.bodyToWorld,
        };
        if (const auto preview = std::ranges::find(preview_, primary.target, &ColliderTransformEdit::target); preview != preview_.end())
            adapted.primarySelectionPreviewWorldTransform = Math::Multiply(primary.bodyToWorld, preview->transform.ToMatrix());
        return adapted;
    }

    /** @copydoc ColliderGizmoController::DrawGuides */
    void ColliderGizmoController::DrawGuides(ImDrawList &drawList, const ColliderGizmoDrawContext &context) const {
        const auto &frame = context.frame;
        const auto &view = context.view;
        if (frame.width <= 0 || frame.height <= 0)
            return;
        drawList.PushClipRect(frame.origin, {frame.origin.x + frame.width, frame.origin.y + frame.height}, true);
        for (const auto &committed : view.viewportColliders) {
            if (!committed.visible || committed.diagnostic || !GuideSelected(view, committed))
                continue;
            auto collider = committed;
            if (const auto preview = std::ranges::find(preview_, collider.target, &ColliderTransformEdit::target);
                preview != preview_.end())
                collider.localTransform = preview->transform;
            const auto wire = BuildColliderWireframe(collider);
            if (wire.HasError())
                continue;
            const bool selected = std::ranges::find(view.selectedColliders, collider.target) != view.selectedColliders.end();
            DrawGuideWire(drawList, frame, wire.Value(), selected);
        }
        drawList.PopClipRect();
    }

    /** @copydoc ColliderGizmoController::Advance */
    void ColliderGizmoController::Advance(const ColliderGizmoDrawContext &context, const TransformGizmoIntent &gesture) {
        const auto &view = context.view;
        if (!request_) {
            request_ = ColliderViewportRequest{view.physicsContext,
                                               view.colliderSelectionRevision,
                                               {view.selectedColliders.begin(), view.selectedColliders.end()},
                                               {}};
            baseline_.clear();
            for (const auto target : request_->selection) {
                const auto child = std::ranges::find(view.viewportColliders, target, &ColliderPresentation::target);
                if (child != view.viewportColliders.end())
                    baseline_.push_back(*child);
            }
        }
        if (gesture.action == TransformGizmoAction::None)
            return;
        const auto primaryWorld =
            Math::TryDecomposeAffineTRS(Math::Multiply(baseline_.front().bodyToWorld, baseline_.front().localTransform.ToMatrix()));
        if (primaryWorld.HasError()) {
            diagnostic_ = primaryWorld.ErrorValue();
            preview_.clear();
            return;
        }
        const Math::Quaternion axes =
            view.transform.activeTransformSpace == EditorTransformSpace::Local ? primaryWorld.Value().rotation : Math::Quaternion{};
        auto evaluated = EvaluateColliderGroupTransform(baseline_, gesture.transform, context.frame.input.modifiers.control, axes);
        if (evaluated.HasError()) {
            if (!diagnostic_)
                LOG_ERROR("editor.collider_gizmo", "%s", evaluated.ErrorValue().message.c_str());
            diagnostic_ = evaluated.ErrorValue();
            preview_.clear();
            return;
        }
        diagnostic_.reset();
        preview_ = std::move(evaluated).Value();
        if (gesture.action == TransformGizmoAction::Commit) {
            context.command.command = EditorWorkspaceViewCommand::CommitPhysicsColliders;
            request_->edits = preview_;
            context.command.colliderPayload = std::move(request_);
            baseline_.clear();
            preview_.clear();
            request_.reset();
        }
    }

    /** @copydoc ColliderGizmoController::Draw */
    bool ColliderGizmoController::Draw(ImDrawList &drawList, const ColliderGizmoDrawContext &context, ViewportInteractionCapture &capture,
                                       const EditorGuiContext &gui) {
        const auto &view = context.view;
        if (HasStaleRequest(view)) {
            capture.Cancel(Input::CaptureCancellationReason::Explicit);
            Reset();
            if (view.playState == EditorPlayState::Idle)
                DrawGuides(drawList, context);
            return true;
        }
        if (view.playState != EditorPlayState::Idle) {
            Reset();
            return false;
        }
        DrawGuides(drawList, context);
        if (view.selectedColliders.empty() || !view.physicsContext.canEdit) {
            if (gizmo_.IsActive())
                capture.Cancel(Input::CaptureCancellationReason::Explicit);
            Reset();
            return false;
        }
        const auto primary = std::ranges::find(view.viewportColliders, view.selectedColliders.front(), &ColliderPresentation::target);
        if (primary == view.viewportColliders.end() || !primary->editable || !primary->visible) {
            if (gizmo_.IsActive())
                capture.Cancel(Input::CaptureCancellationReason::Explicit);
            Reset();
            return true;
        }
        const bool consumed = AdvanceGizmo(drawList, context, *primary, capture);
        DrawHint(drawList, context.frame, gui);
        if (consumed)
            return true;
        return PickChild(context);
    }

    /** @copydoc ColliderGizmoController::AdvanceGizmo */
    bool ColliderGizmoController::AdvanceGizmo(ImDrawList &drawList, const ColliderGizmoDrawContext &context,
                                               const ColliderPresentation &primary, ViewportInteractionCapture &capture) {
        const auto &frame = context.frame;
        const auto view = Adapt(context.view.transform, primary);
        TransformGizmoIntent gesture;
        const bool consumed = gizmo_.Draw(drawList,
                                          {.origin = frame.origin,
                                           .width = frame.width,
                                           .height = frame.height,
                                           .hovered = frame.hovered,
                                           .input = frame.input,
                                           .viewModel = view,
                                           .intent = gesture,
                                           .depthRange = frame.depthRange},
                                          capture);
        if (gesture.action == TransformGizmoAction::Cancel) {
            baseline_.clear();
            preview_.clear();
            request_.reset();
            diagnostic_.reset();
        } else if (gizmo_.IsActive() || gesture.action == TransformGizmoAction::Commit) {
            Advance(context, gesture);
        } else if (request_) {
            request_.reset();
            baseline_.clear();
            preview_.clear();
        }
        return consumed;
    }

    /** @copydoc ColliderGizmoController::PickChild */
    bool ColliderGizmoController::PickChild(const ColliderGizmoDrawContext &context) const {
        const auto &view = context.view;
        const auto &frame = context.frame;
        if (!frame.hovered || frame.input.modifiers.alt || !frame.input.State(Input::PointerButton::Primary).pressed)
            return false;
        const auto ray = BuildEditorViewportRay(view.transform.viewportCamera, (frame.input.pointer.x - frame.origin.x) / frame.width,
                                                (frame.input.pointer.y - frame.origin.y) / frame.height,
                                                frame.width / frame.height, frame.depthRange);
        if (ray.HasError())
            return true;
        const auto picked = PickPhysicsCollider(view.viewportColliders, ray.Value());
        if (picked.HasError())
            return true;
        std::vector<ColliderEditTarget> selection;
        if (frame.input.modifiers.control || frame.input.modifiers.command)
            selection.assign(view.selectedColliders.begin(), view.selectedColliders.end());
        if (picked.Value()) {
            const auto found = std::ranges::find(selection, *picked.Value());
            if (found == selection.end())
                selection.push_back(*picked.Value());
            else
                selection.erase(found);
        }
        context.command.command = EditorWorkspaceViewCommand::SelectPhysicsColliders;
        context.command.colliderPayload =
            ColliderViewportRequest{view.physicsContext, view.colliderSelectionRevision, std::move(selection), {}};
        return true;
    }

    /** @copydoc ColliderGizmoController::DrawHint */
    void ColliderGizmoController::DrawHint(ImDrawList &drawList, const TransformGizmoDrawContext &context,
                                           const EditorGuiContext &gui) const {
        const auto &hint =
            gui.localization.Get("editor", diagnostic_ ? "workspace.physics.gizmo_rejected" : "workspace.physics.gizmo_hint");
        const float wrapWidth = std::max(1.0F, context.width - 32);
        const float textHeight = ImGui::CalcTextSize(hint.c_str(), nullptr, false, wrapWidth).y;
        const float top = std::max(context.origin.y, context.origin.y + context.height - textHeight - 16);
        drawList.PushClipRect(context.origin, {context.origin.x + context.width, context.origin.y + context.height}, true);
        drawList.AddText(nullptr, 0, {context.origin.x + 16, top}, Theme::U32(diagnostic_ ? Theme::Err() : Theme::Text()), hint.c_str(),
                         nullptr, wrapWidth);
        drawList.PopClipRect();
    }

    /** @copydoc ColliderGizmoController::HasStaleRequest */
    bool ColliderGizmoController::HasStaleRequest(const ViewportInteractionView &view) const noexcept {
        return request_ &&
               (request_->context.session != view.physicsContext.session || request_->context.revision != view.physicsContext.revision ||
                request_->context.state != view.physicsContext.state || request_->selectionRevision != view.colliderSelectionRevision ||
                !std::ranges::equal(request_->selection, view.selectedColliders) || !view.physicsContext.canEdit ||
                view.playState != EditorPlayState::Idle);
    }
}  // namespace Horo::Editor
