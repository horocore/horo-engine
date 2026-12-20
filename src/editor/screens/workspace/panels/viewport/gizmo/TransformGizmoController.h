#pragma once

#include "Horo/Runtime/Input.h"
#include "Horo/Scene/SceneObjectId.h"
#include "TransformGizmoMath.h"

#include <imgui.h>
#include <optional>
#include <span>
#include <utility>

namespace Horo::Editor {
    struct EditorViewportCamera;
    struct TransformGizmoFrameGeometry;
    class ViewportInteractionCapture;

    /** @brief Source values for one transform target at the current frame. */
    struct TransformGizmoTarget {
        SceneSource::SceneObjectId id;
        Math::Transform localTransform;
        bool effectivelyLocked{};
    };

    /** @brief Render and selection data borrowed by one gizmo draw. */
    struct TransformGizmoView {
        const EditorViewportCamera &viewportCamera;
        EditorTransformTool activeTransformTool{};
        EditorTransformSpace activeTransformSpace{};
        std::optional<TransformGizmoTarget> target;
        std::optional<Math::Mat4> primarySelectionWorldTransform;
        std::optional<Math::Mat4> primarySelectionPreviewWorldTransform;
        std::optional<Math::Mat4> primarySelectionParentWorldTransform;
        std::optional<Math::Aabb> primarySnapBounds{};
        std::span<const std::pair<Math::Aabb, Math::Mat4>> snapTargets{};
    };

    /** @brief One transform gesture for the owner to preview, commit or cancel. */
    enum class TransformGizmoAction {
        None,
        Preview,
        Commit,
        Cancel
    };

    /** @brief Target and local transform accompany preview and commit actions. */
    struct TransformGizmoIntent {
        TransformGizmoAction action{};
        SceneSource::SceneObjectId object;
        Math::Transform transform;
    };

    /** @brief Frame-local inputs used to draw and advance a transform gizmo. */
    struct TransformGizmoDrawContext {
        ImVec2 origin{};
        float width{0.0F};
        float height{0.0F};
        bool hovered{false};
        const Input::RawInputSnapshot &input;
        const TransformGizmoView &viewModel;
        TransformGizmoIntent &intent;
        std::optional<int> contributedAxis; /**< Host-validated exact current provider pick. */
        Math::ClipDepthRange depthRange{Math::ClipDepthRange::NegativeOneToOne};
    };

    /**
     * @brief Owns one viewport transform-gizmo interaction session and emits semantic preview/commit commands.
     *
     * The controller owns only transient pointer interaction state. Scene and viewport state remain owned by the
     * workspace controller.
     */
    class TransformGizmoController {
    public:
        void OnCaptureCancelled() noexcept;
        void Reset() noexcept;

        [[nodiscard]] bool IsActive() const noexcept;
        /** @brief Emits a pending cancellation without processing pointer input. */
        [[nodiscard]] bool ConsumePendingCancellation() noexcept;

        /**
         * @brief Draws the current gizmo and advances its pointer interaction.
         * @return True when the gizmo consumed the viewport interaction for this frame.
         */
        [[nodiscard]] bool Draw(ImDrawList &drawList, const TransformGizmoDrawContext &context, ViewportInteractionCapture &capture);

    private:
        struct DragSession {
            SceneSource::SceneObjectId object;
            EditorTransformTool tool{EditorTransformTool::Move};
            EditorTransformSpace space{EditorTransformSpace::Local};
            int axis{0}; /**< X/Y/Z, 3 for uniform scale, or 4-6 for move planes. */
            Math::Transform draftTransform;
            TransformGizmoMathSession math;
            Math::Vec3 currentWorldPosition;
            Math::Vec3 currentRotationVector; /**< Current point on the active rotation plane; meaningful only for Rotate. */
            std::optional<Math::Vec3> startPlanePoint;
            ImVec2 startMouse{};
            ImVec2 screenDirection{};
        };

        [[nodiscard]] Result<void> TryBeginDrag(const TransformGizmoFrameGeometry &geometry, const Math::Mat4 &worldTransform,
                                                const TransformGizmoTarget &selectedObject, const TransformGizmoDrawContext &context,
                                                ViewportInteractionCapture &capture);
        [[nodiscard]] bool HasInvalidDrag(const TransformGizmoView &viewModel) const noexcept;
        /** @brief Reports a failed geometry projection and cancels any active drag. */
        [[nodiscard]] bool HandleGeometryFailure(const Error &error, TransformGizmoIntent &intent, ViewportInteractionCapture &capture);
        void AdvanceDrag(ImDrawList &draw, const TransformGizmoDrawContext &context, ViewportInteractionCapture &capture);

        std::optional<DragSession> drag_;
        bool cancelPreviewOnNextDraw_{false};
        bool geometryFailureReported_{false};
    };
}  // namespace Horo::Editor
