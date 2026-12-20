#include "TransformGizmoController.h"

#include "Horo/Foundation/Logging/Logger.h"
#include "TransformGizmoGeometry.h"
#include "editor/screens/workspace/panels/viewport/interaction/ViewportInteractionCapture.h"
#include "snap/BoxSnap.h"

#include <algorithm>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Project authored local bounds without inflating them to a world AABB. */
        Snap::Box SnapBox(const Math::Aabb &bounds, const Math::Mat4 &world) {
            const auto e = bounds.Extents();
            return {Snap::point(Math::TransformAffinePoint(world, bounds.Center())),
                    {Snap::point(Math::TransformDirection(world, {e.x, 0, 0})), Snap::point(Math::TransformDirection(world, {0, e.y, 0})),
                     Snap::point(Math::TransformDirection(world, {0, 0, e.z}))}};
        }

        /** @brief Recompute from the unsnapped gesture to avoid accumulating corrections. */
        void SnapMove(ImDrawList &draw, const TransformGizmoDrawContext &context, const TransformGizmoMathSession &math,
                      TransformGizmoMathOutcome &draft) {
            const auto &view = context.viewModel;
            if (!view.primarySnapBounds || !ImGui::IsKeyDown(ImGuiKey_V))
                return;
            auto moving = SnapBox(*view.primarySnapBounds, math.initialWorldTransform);
            moving.center = moving.center + Snap::point(draft.worldPosition - math.initialWorldPosition);
            Snap::Match match;
            for (const auto &[bounds, world] : view.snapTargets)
                match.consider(moving, SnapBox(bounds, world));
            if (!match.visible)
                return;
            if (match.engaged()) {
                const auto d = match.correction();
                const auto world = draft.worldPosition + Math::Vec3{d.x, d.y, d.z};
                const auto local = Math::TryTransformPoint(math.parentWorldInverse, world);
                if (!local.HasValue())
                    return;
                draft.worldPosition = world;
                draft.localTransform.translation = local.Value();
            }
            const auto p = match.source, q = match.target;
            DrawSnapGuide(draw, view.viewportCamera, {p.x, p.y, p.z}, {q.x, q.y, q.z}, context.origin, context.width, context.height,
                          context.depthRange, match.engaged());
        }

        [[nodiscard]] bool IsTransformTool(const EditorTransformTool tool) noexcept {
            using enum EditorTransformTool;
            return tool == Move || tool == Rotate || tool == Scale;
        }

        [[nodiscard]] bool CanDrawTransformGizmo(const TransformGizmoView &viewModel) noexcept {
            return IsTransformTool(viewModel.activeTransformTool) && viewModel.target && !viewModel.target->effectivelyLocked &&
                   viewModel.primarySelectionWorldTransform.has_value() && viewModel.primarySelectionParentWorldTransform.has_value();
        }
    }  // namespace

    void TransformGizmoController::OnCaptureCancelled() noexcept {
        if (drag_.has_value())
            cancelPreviewOnNextDraw_ = true;
        drag_.reset();
    }

    void TransformGizmoController::Reset() noexcept {
        drag_.reset();
        cancelPreviewOnNextDraw_ = false;
        geometryFailureReported_ = false;
    }

    bool TransformGizmoController::IsActive() const noexcept {
        return drag_.has_value();
    }

    bool TransformGizmoController::ConsumePendingCancellation() noexcept {
        return std::exchange(cancelPreviewOnNextDraw_, false);
    }

    bool TransformGizmoController::HasInvalidDrag(const TransformGizmoView &viewModel) const noexcept {
        if (!drag_.has_value())
            return false;
        return !viewModel.target || viewModel.target->id != drag_->object || !IsTransformTool(viewModel.activeTransformTool) ||
               viewModel.target->effectivelyLocked || viewModel.activeTransformTool != drag_->tool ||
               viewModel.activeTransformSpace != drag_->space;
    }

    /** @copydoc TransformGizmoController::HandleGeometryFailure */
    bool TransformGizmoController::HandleGeometryFailure(const Error &error, TransformGizmoIntent &intent,
                                                         ViewportInteractionCapture &capture) {
        if (!geometryFailureReported_) {
            LOG_ERROR("editor.viewport_gizmo", "Gizmo geometry failed: %s", error.message.c_str());
            geometryFailureReported_ = true;
        }
        if (!drag_.has_value())
            return false;
        capture.Cancel(Input::CaptureCancellationReason::Explicit);
        cancelPreviewOnNextDraw_ = false;
        intent.action = TransformGizmoAction::Cancel;
        return true;
    }

    bool TransformGizmoController::Draw(ImDrawList &drawList, const TransformGizmoDrawContext &context,
                                        ViewportInteractionCapture &capture) {
        if (ConsumePendingCancellation()) {
            context.intent.action = TransformGizmoAction::Cancel;
            return true;
        }

        const auto &viewModel = context.viewModel;
        if (HasInvalidDrag(viewModel)) {
            capture.Cancel(Input::CaptureCancellationReason::Explicit);
            cancelPreviewOnNextDraw_ = false;
            context.intent.action = TransformGizmoAction::Cancel;
            return true;
        }

        std::optional<ImVec2> rotationCenter;
        if (CanDrawTransformGizmo(viewModel)) {
            const Math::Mat4 &worldTransform = viewModel.primarySelectionPreviewWorldTransform.has_value()
                                                   ? *viewModel.primarySelectionPreviewWorldTransform
                                                   : *viewModel.primarySelectionWorldTransform;
            Result<TransformGizmoFrameGeometry> geometry =
                DrawTransformGizmoGeometry(drawList, TransformGizmoGeometryRequest{
                                                         .camera = viewModel.viewportCamera,
                                                         .worldTransform = worldTransform,
                                                         .tool = viewModel.activeTransformTool,
                                                         .space = viewModel.activeTransformSpace,
                                                         .depthRange = context.depthRange,
                                                         .activeAxis = drag_.has_value() ? std::optional{drag_->axis} : std::nullopt,
                                                         .activeWorldPosition =
                                                             drag_.has_value() ? std::optional{drag_->currentWorldPosition} : std::nullopt,
                                                         .origin = context.origin,
                                                         .width = context.width,
                                                         .height = context.height,
                                                         .pointer = ImVec2{context.input.pointer.x, context.input.pointer.y},
                                                         .hovered = context.hovered,
                                                     });
            if (geometry.HasError())
                return HandleGeometryFailure(geometry.ErrorValue(), context.intent, capture);
            geometryFailureReported_ = false;
            auto frameGeometry = std::move(geometry).Value();
            rotationCenter = frameGeometry.center;
            if (context.hovered && context.contributedAxis.has_value())
                frameGeometry.hoveredAxis = context.contributedAxis;
            const Result<void> begun = TryBeginDrag(frameGeometry, worldTransform, *viewModel.target, context, capture);
            if (begun.HasError()) {
                LOG_ERROR("editor.viewport_gizmo", "Gizmo drag rejected: %s", begun.ErrorValue().message.c_str());
            }
        }

        if (!drag_.has_value())
            return false;
        AdvanceDrag(drawList, context, capture);
        if (drag_.has_value() && drag_->tool == EditorTransformTool::Rotate && rotationCenter.has_value()) {
            if (const Result<void> sweep =
                    DrawTransformGizmoRotationSweep(drawList, viewModel.viewportCamera, *rotationCenter, drag_->math.worldAxis,
                                                    drag_->math.startRotationVector, drag_->currentRotationVector);
                sweep.HasError())
                LOG_ERROR("editor.viewport_gizmo", "Gizmo rotation sweep failed: %s", sweep.ErrorValue().message.c_str());
            const Result<void> pin = DrawTransformGizmoRotationPin(drawList, viewModel.viewportCamera, *rotationCenter,
                                                                   drag_->currentRotationVector, drag_->axis);
            if (pin.HasError())
                LOG_ERROR("editor.viewport_gizmo", "Gizmo rotation pin failed: %s", pin.ErrorValue().message.c_str());
        }
        return true;
    }

    Result<void> TransformGizmoController::TryBeginDrag(const TransformGizmoFrameGeometry &geometry, const Math::Mat4 &worldTransform,
                                                        const TransformGizmoTarget &selectedObject,
                                                        const TransformGizmoDrawContext &context, ViewportInteractionCapture &capture) {
        const Input::RawInputSnapshot &input = context.input;
        const auto &viewModel = context.viewModel;
        if (drag_.has_value() || !geometry.hoveredAxis.has_value() || !input.State(Input::PointerButton::Primary).pressed ||
            !capture.Begin(Input::PointerButton::Primary))
            return Result<void>::Success();

        const int axis = *geometry.hoveredAxis;
        Math::Vec3 chosenAxis{};
        if (axis < 3)
            chosenAxis = geometry.worldAxes[axis];
        else if (axis >= 4)
            chosenAxis = geometry.worldAxes[axis - 4];
        const ImVec2 direction = axis < 3 ? geometry.screenDirections[axis] : ImVec2{0.7071F, -0.7071F};
        const ImVec2 pointer{input.pointer.x, input.pointer.y};
        std::optional<Math::Vec3> startRotationVector;
        std::optional<Math::Vec3> startPlanePoint;
        if (viewModel.activeTransformTool == EditorTransformTool::Rotate) {
            const Result<std::optional<Math::Vec3>> projected = ProjectTransformGizmoRotationVector({.camera = viewModel.viewportCamera,
                                                                                                     .center = geometry.worldPosition,
                                                                                                     .normal = chosenAxis,
                                                                                                     .pointer = pointer,
                                                                                                     .origin = context.origin,
                                                                                                     .width = context.width,
                                                                                                     .height = context.height,
                                                                                                     .depthRange = context.depthRange});
            if (projected.HasError()) {
                capture.Finish();
                return Result<void>::Failure(projected.ErrorValue());
            }
            if (!projected.Value().has_value()) {
                capture.Finish();
                return Result<void>::Success();
            }
            startRotationVector = projected.Value();
        } else if (viewModel.activeTransformTool == EditorTransformTool::Move && axis >= 4) {
            const Result<std::optional<Math::Vec3>> projected = ProjectTransformGizmoPlanePoint({.camera = viewModel.viewportCamera,
                                                                                                 .center = geometry.worldPosition,
                                                                                                 .normal = chosenAxis,
                                                                                                 .pointer = pointer,
                                                                                                 .origin = context.origin,
                                                                                                 .width = context.width,
                                                                                                 .height = context.height,
                                                                                                 .depthRange = context.depthRange});
            if (projected.HasError()) {
                capture.Finish();
                return Result<void>::Failure(projected.ErrorValue());
            }
            if (!projected.Value().has_value()) {
                capture.Finish();
                return Result<void>::Success();
            }
            startPlanePoint = projected.Value();
        }

        Result<TransformGizmoMathSession> math = BeginTransformGizmoMath(BeginTransformGizmoMathRequest{
            .tool = viewModel.activeTransformTool,
            .space = viewModel.activeTransformSpace,
            .axis = axis,
            .initialLocalTransform = selectedObject.localTransform,
            .initialWorldTransform = worldTransform,
            .parentWorldTransform = *viewModel.primarySelectionParentWorldTransform,
            .worldAxis = chosenAxis,
            .startRotationVector = startRotationVector,
            .pixelsPerWorldUnit = axis < 3 ? std::max(geometry.pixelsPerWorldUnit[axis], 1.0F) : 1.0F,
        });
        if (math.HasError()) {
            capture.Finish();
            return Result<void>::Failure(math.ErrorValue());
        }

        drag_ = DragSession{
            .object = selectedObject.id,
            .tool = viewModel.activeTransformTool,
            .space = viewModel.activeTransformSpace,
            .axis = axis,
            .draftTransform = selectedObject.localTransform,
            .math = std::move(math).Value(),
            .currentWorldPosition = geometry.worldPosition,
            .currentRotationVector = startRotationVector.value_or(Math::Vec3{}),
            .startPlanePoint = startPlanePoint,
            .startMouse = pointer,
            .screenDirection = direction,
        };
        return Result<void>::Success();
    }

    void TransformGizmoController::AdvanceDrag(ImDrawList &draw, const TransformGizmoDrawContext &context,
                                               ViewportInteractionCapture &capture) {
        const Input::RawInputSnapshot &input = context.input;
        const Input::ButtonState primary = input.State(Input::PointerButton::Primary);
        if (input.State(Input::Key::Escape).pressed) {
            capture.Cancel(Input::CaptureCancellationReason::Escape);
            context.intent.action = TransformGizmoAction::Cancel;
            cancelPreviewOnNextDraw_ = false;
            return;
        }
        if (primary.released) {
            if (drag_->draftTransform != drag_->math.initialLocalTransform) {
                context.intent = {TransformGizmoAction::Commit, drag_->object, drag_->draftTransform};
            }
            drag_.reset();
            capture.Finish();
            return;
        }
        if (!primary.down)
            return;

        const ImVec2 pointer{input.pointer.x, input.pointer.y};
        const ImVec2 mouseDelta{pointer.x - drag_->startMouse.x, pointer.y - drag_->startMouse.y};
        const float projectedPixels = mouseDelta.x * drag_->screenDirection.x + mouseDelta.y * drag_->screenDirection.y;
        std::optional<Math::Vec3> currentRotationVector;
        std::optional<Math::Vec3> worldTranslation;
        if (drag_->tool == EditorTransformTool::Rotate) {
            const Result<std::optional<Math::Vec3>> projected =
                ProjectTransformGizmoRotationVector({.camera = context.viewModel.viewportCamera,
                                                     .center = drag_->math.initialWorldPosition,
                                                     .normal = drag_->math.worldAxis,
                                                     .pointer = pointer,
                                                     .origin = context.origin,
                                                     .width = context.width,
                                                     .height = context.height,
                                                     .depthRange = context.depthRange});
            if (projected.HasError()) {
                LOG_ERROR("editor.viewport_gizmo", "Gizmo rotation projection failed: %s", projected.ErrorValue().message.c_str());
                capture.Cancel(Input::CaptureCancellationReason::Explicit);
                cancelPreviewOnNextDraw_ = false;
                context.intent.action = TransformGizmoAction::Cancel;
                return;
            }
            if (!projected.Value().has_value())
                return;
            currentRotationVector = projected.Value();
        } else if (drag_->tool == EditorTransformTool::Move && drag_->axis >= 4) {
            const Result<std::optional<Math::Vec3>> projected = ProjectTransformGizmoPlanePoint({.camera = context.viewModel.viewportCamera,
                                                                                                 .center = drag_->math.initialWorldPosition,
                                                                                                 .normal = drag_->math.worldAxis,
                                                                                                 .pointer = pointer,
                                                                                                 .origin = context.origin,
                                                                                                 .width = context.width,
                                                                                                 .height = context.height,
                                                                                                 .depthRange = context.depthRange});
            if (projected.HasError()) {
                LOG_ERROR("editor.viewport_gizmo", "Gizmo plane projection failed: %s", projected.ErrorValue().message.c_str());
                capture.Cancel(Input::CaptureCancellationReason::Explicit);
                cancelPreviewOnNextDraw_ = false;
                context.intent.action = TransformGizmoAction::Cancel;
                return;
            }
            if (!projected.Value().has_value())
                return;
            worldTranslation = *projected.Value() - *drag_->startPlanePoint;
        }

        Result<TransformGizmoMathOutcome> outcome =
            EvaluateTransformGizmoMath(drag_->math, TransformGizmoMathUpdate{
                                                        .projectedPixels = projectedPixels,
                                                        .currentRotationVector = currentRotationVector,
                                                        .worldTranslation = worldTranslation,
                                                    });
        if (outcome.HasError()) {
            LOG_ERROR("editor.viewport_gizmo", "Gizmo update failed: %s", outcome.ErrorValue().message.c_str());
            capture.Cancel(Input::CaptureCancellationReason::Explicit);
            cancelPreviewOnNextDraw_ = false;
            context.intent.action = TransformGizmoAction::Cancel;
            return;
        }

        auto draft = outcome.Value();
        if (drag_->tool == EditorTransformTool::Move)
            SnapMove(draw, context, drag_->math, draft);
        drag_->currentWorldPosition = draft.worldPosition;
        if (currentRotationVector.has_value())
            drag_->currentRotationVector = *currentRotationVector;
        if (draft.localTransform != drag_->draftTransform) {
            drag_->draftTransform = draft.localTransform;
            context.intent = {TransformGizmoAction::Preview, drag_->object, draft.localTransform};
        }
    }
}  // namespace Horo::Editor
