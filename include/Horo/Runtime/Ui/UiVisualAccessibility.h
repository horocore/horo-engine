#pragma once

/** @file UiVisualAccessibility.h
 * @brief UI-owned immutable scale/contrast preferences and readable typography projection.
 */
#include "Horo/Foundation/ModuleHost.h"
#include "Horo/Runtime/Ui/UiCanvasSpace.h"
#include "Horo/Runtime/Ui/UiVisualIndicators.h"

namespace Horo::Runtime::Ui {
    /** @brief One immutable configuration revision projected to Runtime UI presentation preferences.
     * @details The host captures the preferences from the same configuration. Colours and focus treatments are selected by the
     * ordinary registered style cascade; the UI never changes input focus or visual-safety settings.
     */
    struct UiVisualPresentationPolicy final {
        ConfigurationRevision revision{};
        bool highContrast{};
        bool reduceMotion{};
        UiCanvasScaleFactor scale;                /**< Exact bounded per-user uniform presentation scale. */
        std::uint32_t minimumControlTargetDips{}; /**< Positive view target preference, or zero before composition. */
        bool suppressFlash{};                     /**< Omit tracks explicitly classified as a visual flash. */
        /** @brief Validates a new policy against one exact current value, where revision zero is unconfigured.
         * @param current Last admitted value.
         * @return Success for newer or exactly equal evidence, typed malformed, conflicting or stale failure otherwise.
         */
        [[nodiscard]] Result<void> ValidateReplacement(const UiVisualPresentationPolicy &current) const;
        [[nodiscard]] auto operator<=>(const UiVisualPresentationPolicy &) const noexcept = default;
    };

    /** @brief Frame-captured UI preferences; no renderer quality, theme or bus owns these values. */
    class UiVisualAccessibilitySnapshot final {
    public:
        /** @brief Captures and validates UI visual settings from the frame's authority.
         * @param snapshot Snapshot with the UI contribution registered.
         * @return Typed view or UiErrors::VisualAccessibilityInvalid, preserving last-good consumer state on failure.
         */
        [[nodiscard]] static Result<UiVisualAccessibilitySnapshot> Capture(ConfigurationSnapshot snapshot);
        /** @brief Returns desired layout/font scale, applied once by the owning DPI-aware UI composition.
         * @return Scale in [0.5,3]; capturing alone does not rebuild a font atlas or change native geometry.
         */
        [[nodiscard]] float UiScale() const noexcept;
        /** @brief Returns exact captured scale for DPI and responsive canvas resolution. @return Positive reduced ratio. */
        [[nodiscard]] UiCanvasScaleFactor ScaleFactor() const noexcept;
        /** @brief Returns desired high contrast. @return Same-revision UI preference. */
        [[nodiscard]] bool HighContrast() const noexcept;
        /** @brief Projects one authored visible text role with the editor's readable floor.
         * @param authoredDips Finite positive size in logical DIPs, before user scale.
         * @return Scaled size, never below 16 DIP, or a typed invalid/overflow failure.
         * @details This is a size policy input to the actual font/layout owner, not a drawing bypass.
         */
        [[nodiscard]] Result<float> TextSize(float authoredDips) const;
        /** @brief Returns captured authority identity. @return Configuration revision. */
        [[nodiscard]] ConfigurationRevision Revision() const noexcept;

    private:
        UiVisualAccessibilitySnapshot(ConfigurationSnapshot snapshot, UiCanvasScaleFactor scale, bool highContrast) noexcept;
        ConfigurationSnapshot snapshot_;
        UiCanvasScaleFactor scale_;
        bool highContrast_{};
    };

    /** @brief Returns inert descriptors exclusively for accessibility.visual.ui.*.
     * @return User/NextFrame contribution; ui_scale uses integer thousandths [500,3000].
     * @details No flat-key aliases or source precedence resolver are installed.
     */
    [[nodiscard]] ModuleConfigurationContribution MakeUiVisualAccessibilityContribution();
}  // namespace Horo::Runtime::Ui
