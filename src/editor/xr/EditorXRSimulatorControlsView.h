#pragma once

/** @file EditorXRSimulatorControlsView.h @brief Scoped drawing and edits to a borrowed synthetic control draft. */

#include <cstddef>
#include <cstdint>

namespace Horo::XR {
    enum class XRTrackedDeviceRole : std::uint8_t;
    struct XRSimulatorStep;
}  // namespace Horo::XR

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

    /** @brief Reports whether the selected controller's independent Aim can be added to this draft.
     * @param controls Current validated synthetic draft.
     * @param role LeftController or RightController.
     * @return True when the source is missing and a slot is available. */
    [[nodiscard]] bool CanEnableXRSimulatorAim(const XR::XRSimulatorStep &controls, XR::XRTrackedDeviceRole role) noexcept;

    /** @brief Inserts the selected controller's independent Aim in the current draft.
     * @param controls Current validated synthetic draft.
     * @param role LeftController or RightController.
     * @return True when a source was added. */
    [[nodiscard]] bool EnableXRSimulatorAim(XR::XRSimulatorStep &controls, XR::XRTrackedDeviceRole role) noexcept;

    /** @brief Edits the admitted movement action when the draft includes actions.
     * @param controls Synthetic draft copied from the active model snapshot.
     * @param scope Borrowed localization scope for these controls.
     * @param localization Borrowed localization service for this draw.
     * @return True when the movement value was edited.
     */
    [[nodiscard]] bool DrawXRSimulatorMovement(XR::XRSimulatorStep &controls, const GuiLocalizationScope &scope,
                                               const ILocalizationService &localization);

    /** @brief Seeds synthetic hands when no joint is authored or draws and edits the selected joint.
     * @param controls Synthetic draft copied from the active model snapshot.
     * @param selectedJoint Borrowed nonnegative UI selection, clamped to the available joints.
     * @param enableHands True when the panel's hand authoring button was pressed this draw.
     * @param scope Borrowed localization scope for these controls.
     * @param localization Borrowed localization service for this draw.
     * @return True when the hand control draft should be applied.
     */
    [[nodiscard]] bool DrawXRSimulatorHands(XR::XRSimulatorStep &controls, int &selectedJoint, bool enableHands,
                                            const GuiLocalizationScope &scope, const ILocalizationService &localization);
}  // namespace Horo::Editor
