#pragma once

/** @file EditorXRSimulatorControlsView.h @brief Scoped drawing and edits to a borrowed synthetic control draft. */

#include <cstddef>

namespace Horo::XR {
    struct XRSimulatorStep;
}

namespace Horo::Editor {
    class GuiLocalizationScope;
    class ILocalizationService;

    /** @brief Draws one tracked source's pose and carries head motion to its views.
     * @param controls Synthetic draft copied from the active model snapshot.
     * @param index Source ordinal within the validated draft's source count.
     * @param scope Borrowed localization scope for these controls.
     * @param localization Borrowed localization service for this draw.
     * @return True when the draft was edited.
     */
    [[nodiscard]] bool DrawXRSimulatorSource(XR::XRSimulatorStep &controls, std::size_t index, const GuiLocalizationScope &scope,
                                             const ILocalizationService &localization);

    /** @brief Reports whether an independent left controller Aim can be added to this draft.
     * @param controls Current validated synthetic draft.
     * @return True when the source is missing and a slot is available. */
    [[nodiscard]] bool CanEnableXRSimulatorAim(const XR::XRSimulatorStep &controls) noexcept;

    /** @brief Inserts an independent left controller Aim in the current draft.
     * @param controls Current validated synthetic draft.
     * @return True when a source was added. */
    [[nodiscard]] bool EnableXRSimulatorAim(XR::XRSimulatorStep &controls) noexcept;

    /** @brief Edits the admitted movement action when the draft includes actions.
     * @param controls Synthetic draft copied from the active model snapshot.
     * @param scope Borrowed localization scope for these controls.
     * @param localization Borrowed localization service for this draw.
     * @return True when the movement value was edited.
     */
    [[nodiscard]] bool DrawXRSimulatorMovement(XR::XRSimulatorStep &controls, const GuiLocalizationScope &scope,
                                               const ILocalizationService &localization);

    /** @brief Enables the synthetic hands on explicit intent or draws and edits the selected joint.
     * @param controls Synthetic draft copied from the active model snapshot.
     * @param selectedJoint Borrowed nonnegative UI selection, clamped to the available joints.
     * @param enableHands True when the panel's Enable Hands button was pressed this draw.
     * @param scope Borrowed localization scope for these controls.
     * @param localization Borrowed localization service for this draw.
     * @return True when the hand control draft should be applied.
     */
    [[nodiscard]] bool DrawXRSimulatorHands(XR::XRSimulatorStep &controls, int &selectedJoint, bool enableHands,
                                            const GuiLocalizationScope &scope, const ILocalizationService &localization);
}  // namespace Horo::Editor
