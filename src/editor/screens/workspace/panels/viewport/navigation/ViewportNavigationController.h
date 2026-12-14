#pragma once

#include "editor/core/workspace/EditorViewportNavigationTypes.h"

#include <variant>

namespace Horo::Input {
    struct RawInputSnapshot;
}

namespace Horo::Editor {
    struct EditorViewportCamera;
    class ViewportInteractionCapture;

    /** @brief Requests that the host frame its current selection at this aspect ratio. */
    struct ViewportFocusSelection {
        float aspect;
    };

    /** @brief At most one intent from a routed navigation frame. */
    using ViewportNavigationIntent =
        std::variant<std::monostate, ViewportFocusSelection, EditorViewportNavigationDelta, ViewportPickRequest>;

    /** @brief Committed navigation preferences for this frame. */
    struct ViewportNavigationPreferences {
        int orbitSensitivity{100};
        int panSensitivity{100};
        bool invertOrbitY{};
    };

    /** @brief Frame-local inputs used to update viewport navigation. */
    struct ViewportNavigationUpdateContext {
        Math::Vec2 origin{};
        float width{0.0F};
        float height{0.0F};
        bool hovered{false};
        const Input::RawInputSnapshot &input;
        const EditorViewportCamera &camera;
        ViewportNavigationPreferences preferences;
        bool hasSelectionBounds{};
        float deltaSeconds{0.0F};
        Math::ClipDepthRange depthRange{Math::ClipDepthRange::NegativeOneToOne};
    };

    /** @brief Maps routed viewport input to camera, focus, and picking commands without owning viewport state. */
    class ViewportNavigationController {
    public:
        void Reset() noexcept;

        [[nodiscard]] bool IsActive() const noexcept;

        /** @brief Advances the pointer session and resolves the highest-priority input.
         * @param context Borrowed frame state.
         * @param capture Routed pointer owner.
         * @return Focus, navigation, picking, or no intent for the frame. */
        [[nodiscard]] ViewportNavigationIntent Update(const ViewportNavigationUpdateContext &context, ViewportInteractionCapture &capture);

    private:
        enum class Mode {
            None,
            Fly,
            Pan,
            Orbit,
        };

        void TryBeginNavigation(const ViewportNavigationUpdateContext &context, ViewportInteractionCapture &capture);
        void EndReleasedNavigation(const Input::RawInputSnapshot &input, ViewportInteractionCapture &capture);
        [[nodiscard]] EditorViewportNavigationDelta BuildNavigationDelta(const ViewportNavigationUpdateContext &context) const;
        void ApplyPointerNavigation(const ViewportNavigationUpdateContext &context, float orbitSensitivity, float panSensitivity,
                                    EditorViewportNavigationDelta &navigation) const;
        void ApplyFlyNavigation(const ViewportNavigationUpdateContext &context, EditorViewportNavigationDelta &navigation) const;
        /** @brief Resolves focus before camera motion and camera motion before picking. */
        [[nodiscard]] ViewportNavigationIntent ResolveIntent(const ViewportNavigationUpdateContext &context,
                                                             const EditorViewportNavigationDelta &navigation,
                                                             const ViewportInteractionCapture &capture) const;

        Mode mode_{Mode::None};
    };
}  // namespace Horo::Editor
