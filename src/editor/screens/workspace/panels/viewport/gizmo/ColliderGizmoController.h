#pragma once

#include "Horo/Editor/ColliderPresentation.h"
#include "TransformGizmoController.h"
#include "editor/core/workspace/ColliderViewportRequest.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Horo::Editor {
    class ILocalizationService;

    /** @brief Frame-local view projected by the viewport before routing gizmo input. */
    struct ViewportInteractionView {
        TransformGizmoView transform;
        std::optional<SceneSource::SceneObjectId> primarySelection;
        std::span<const ColliderPresentation> viewportColliders;
        std::span<const ColliderEditTarget> selectedColliders;
        SceneTransactionContext physicsContext;
        std::uint64_t colliderSelectionRevision{};
        bool sceneEditMode{false};
        bool hasSelectionBounds{};
    };

    /** @brief Selects collider contributors or commits their detached transforms. */
    enum class ColliderViewportAction {
        Select,
        Commit
    };

    /** @brief One collider operation carrying the exact document and selection evidence. */
    struct ColliderViewportIntent {
        ColliderViewportAction action;
        ColliderViewportRequest request;
    };

    /** @brief Collider input and intent destination, borrowed for the synchronous draw. */
    struct ColliderGizmoDrawContext {
        const TransformGizmoDrawContext &frame;
        const ViewportInteractionView &view;
        std::optional<ColliderViewportIntent> &intent;
    };

    /** @brief Backend-neutral collider overlay and transient pointer session; the host alone owns document/history edits. */
    class ColliderGizmoController final {
    public:
        /** @brief Discard all pointer-derived state at panel teardown. */
        void Reset() noexcept;
        /** @brief Invalidate a gesture synchronously when capture is lost. */
        void OnCaptureCancelled() noexcept;
        /** @brief Whether this adapter currently owns a pointer gesture. */
        [[nodiscard]] bool IsActive() const noexcept;
        /** @brief Drain a cancelled preview without issuing an authored command. */
        [[nodiscard]] bool ConsumePendingCancellation() noexcept;
        /** @brief Draw collider guides and emit one fenced child-selection or commit request.
         * @param drawList Viewport overlay. @param context Routed logical-pixel frame input.
         * @param capture Exclusive pointer owner. @param localization Labels for the gesture hint.
         * @return Whether input was consumed.
         */
        [[nodiscard]] bool Draw(ImDrawList &drawList, const ColliderGizmoDrawContext &context, ViewportInteractionCapture &capture,
                                const ILocalizationService &localization);

    private:
        /** @brief Advance the shared transform gizmo and translate its detached preview/commit semantics. */
        [[nodiscard]] bool AdvanceGizmo(ImDrawList &drawList, const ColliderGizmoDrawContext &context, const ColliderPresentation &primary,
                                        ViewportInteractionCapture &capture);
        /** @brief Resolve an exact analytic child hit into a fenced selection intent. */
        [[nodiscard]] bool PickChild(const ColliderGizmoDrawContext &context) const;
        /** @brief Wrap localized gesture feedback within the available logical viewport bounds. */
        void DrawHint(ImDrawList &drawList, const TransformGizmoDrawContext &context, const ILocalizationService &localization) const;
        /** @brief Detect document, selection or lifecycle invalidation before processing pointer input. */
        [[nodiscard]] bool HasStaleRequest(const ViewportInteractionView &view) const noexcept;
        /** @brief Project one collider pivot into the shared transform gizmo. */
        [[nodiscard]] TransformGizmoView Adapt(const TransformGizmoView &view, const ColliderPresentation &primary) const;
        /** @brief Draw fixed world geometry clipped to this viewport using the active renderer's depth convention. */
        void DrawGuides(ImDrawList &drawList, const ColliderGizmoDrawContext &context) const;
        /** @brief Capture and evaluate a transient group preview, producing no document mutation. */
        void Advance(const ColliderGizmoDrawContext &context, const TransformGizmoIntent &gesture);
        TransformGizmoController gizmo_;
        std::vector<ColliderPresentation> baseline_;
        std::vector<ColliderTransformEdit> preview_;
        std::optional<ColliderViewportRequest> request_;
        std::optional<Error> diagnostic_;
    };
}  // namespace Horo::Editor
