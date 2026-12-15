#pragma once

#include "editor/screens/workspace/panels/viewport/gizmo/ColliderGizmoController.h"
#include "editor/screens/workspace/panels/viewport/gizmo/TransformGizmoController.h"
#include "editor/screens/workspace/panels/viewport/interaction/ViewportInteractionCapture.h"
#include "editor/screens/workspace/panels/viewport/navigation/ViewportNavigationController.h"

#include <optional>
#include <variant>

namespace Horo::Editor {
    /** @brief At most one detached action from a routed pointer frame. */
    using ViewportInteractionIntent = std::variant<ViewportNavigationIntent, TransformGizmoIntent, ColliderViewportIntent>;

    /** @brief Distinguishes local collider cleanup from an object preview owned by the document. */
    enum class ViewportInteractionCancellation {
        None,
        ColliderPreview,
        ObjectTransformPreview
    };

    /** @brief Frame-local inputs used to coordinate viewport pointer interactions. */
    struct ViewportInteractionDrawContext {
        ImDrawList &drawList;
        ImVec2 origin{};
        float width{0.0F};
        float height{0.0F};
        bool hovered{false};
        const ViewportInteractionView &view;
        const ILocalizationService &localization;
        ViewportNavigationPreferences navigationPreferences;
        float deltaSeconds{0.0F};
        std::optional<int> contributedAxis; /**< Host-validated exact current provider pick. */
        Math::ClipDepthRange depthRange{Math::ClipDepthRange::NegativeOneToOne};
    };

    /**
     * @brief Coordinates mutually exclusive viewport navigation and transform-gizmo pointer interactions.
     *
     * This object owns transient input sessions only. It returns detached intents and never mutates scene or
     * viewport authorities directly.
     */
    class ViewportInteractionController final : public IViewportCaptureCancellationSink {
    public:
        ViewportInteractionController() noexcept;

        void Attach(Input::InputRouter &router, Input::InputContextToken &workspaceContext) noexcept;
        void Detach() noexcept;

        [[nodiscard]] bool IsActive() const noexcept;
        /** @brief Drains an already-queued cancellation while routed input is blocked.
         * @return The preview whose capture ended, if any.
         */
        [[nodiscard]] ViewportInteractionCancellation ConsumePendingCancellation() noexcept;

        /** @brief Release transient input when no usable viewport surface can process pointer releases.
         * @return The preview whose capture ended, if any. Collider previews remain local.
         */
        [[nodiscard]] ViewportInteractionCancellation CancelForUnavailableSurface() noexcept;

        /** @brief Draws and advances the highest-priority gesture for the current routed frame.
         * @param context Borrowed frame inputs, including the rendered selection evidence.
         * @return The detached action, or an empty navigation intent.
         */
        [[nodiscard]] ViewportInteractionIntent Draw(const ViewportInteractionDrawContext &context);
        /** @brief Cancels a provider-owned interaction through normal preview rollback. */
        void CancelContribution() noexcept;

        void OnViewportCaptureCancelled(Input::CaptureCancellationReason reason) noexcept override;

    private:
        ViewportInteractionCapture capture_;
        ViewportNavigationController navigation_;
        TransformGizmoController gizmo_;
        ColliderGizmoController colliders_;
    };
}  // namespace Horo::Editor
