#include "Horo/Runtime/Input.h"
#include "InputAxisProcessing.h"
#include "InputErrors.h"
#include "InputRouterInternal.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace Horo::Input {
    namespace {
        /** @brief Finds a frame-local physical button edge in the bounded canonical or raw button span. */
        std::optional<std::size_t> PressedButton(const std::span<const ButtonState> buttons) {
            const auto found = std::ranges::find_if(buttons, [](const ButtonState &state) {
                return state.pressed;
            });
            return found == buttons.end() ? std::nullopt : std::optional{static_cast<std::size_t>(found - buttons.begin())};
        }

        /** @brief Arms near-center axes and requires deliberate motion from a stored baseline. */
        std::optional<std::size_t> MovedAxis(const std::span<const float> current, const std::span<float> baseline) {
            for (std::size_t index = 0; index < current.size(); ++index) {
                if (std::abs(current[index]) < 0.25F)
                    baseline[index] = current[index];
                if (std::abs(current[index]) >= 0.75F && std::abs(current[index] - baseline[index]) >= 0.5F)
                    return index;
            }
            return std::nullopt;
        }

        /** @brief Orients an analog capture gesture toward a positive output; Digital controls remain boolean. */
        float CaptureScale(const float value, const ActionValueType valueType) noexcept {
            return valueType != ActionValueType::Digital && value < 0.0F ? -1.0F : 1.0F;
        }

        /** @brief Converts the host's explicit raw-axis range into the persisted binding policy. */
        DeadzoneKind RawAxisPolicy(const RawAxisCaptureRange range) noexcept {
            if (range == RawAxisCaptureRange::RestingNegativeOne)
                return DeadzoneKind::UnipolarFromNegativeOne;
            if (range == RawAxisCaptureRange::RestingPositiveOne)
                return DeadzoneKind::UnipolarFromPositiveOne;
            return DeadzoneKind::Axial;
        }

        /** @brief Rejects ambiguous starting samples instead of inferring a trigger from a held stick. */
        BindingCaptureResult RawAxisBinding(const GamepadState &gamepad, GamepadState &baseline, const ActionValueType valueType,
                                            const RawAxisCaptureRange range) {
            const DeadzoneKind policy = RawAxisPolicy(range);
            for (std::size_t index = 0; index < gamepad.rawAxes.size(); ++index) {
                const float current = Detail::NormalizeAxisRange(gamepad.rawAxes[index], policy);
                const float initial = Detail::NormalizeAxisRange(baseline.rawAxes[index], policy);
                if (std::abs(initial) > 0.25F) {
                    if (std::abs(current - initial) >= 0.5F)
                        return {BindingCaptureStatus::NeedsAxisCalibration, {}};
                    continue;
                }
                if (std::abs(current) < 0.25F)
                    baseline.rawAxes[index] = gamepad.rawAxes[index];
                if (std::abs(current) >= 0.75F && std::abs(current - initial) >= 0.5F)
                    return {BindingCaptureStatus::Captured, InputBinding{.kind = BindingControlKind::RawGamepadAxis,
                                                                         .rawControl = static_cast<std::uint16_t>(index),
                                                                         .scale = CaptureScale(current, valueType),
                                                                         .deadzoneKind = policy,
                                                                         .deadzone = std::max(0.15F, std::abs(initial))}};
            }
            return {};
        }

        /** @brief Selects canonical controls before raw fallback without using adapter display labels as identity. */
        BindingCaptureResult GamepadBinding(const GamepadState &gamepad, GamepadState &baseline, const ActionValueType valueType,
                                            const RawAxisCaptureRange range) {
            if (const auto button = PressedButton(gamepad.buttons))
                return {BindingCaptureStatus::Captured,
                        InputBinding{.kind = BindingControlKind::GamepadButton, .gamepadButton = static_cast<GamepadButton>(*button)}};
            if (const auto button = PressedButton(gamepad.rawButtons))
                return {BindingCaptureStatus::Captured,
                        InputBinding{.kind = BindingControlKind::RawGamepadButton, .rawControl = static_cast<std::uint16_t>(*button)}};
            if (const auto axis = MovedAxis(gamepad.axes, baseline.axes))
                return {BindingCaptureStatus::Captured, InputBinding{.kind = BindingControlKind::GamepadAxis,
                                                                     .gamepadAxis = static_cast<GamepadAxis>(*axis),
                                                                     .scale = CaptureScale(gamepad.axes[*axis], valueType),
                                                                     .deadzoneKind = DeadzoneKind::Axial,
                                                                     .deadzone = 0.15F}};
            return RawAxisBinding(gamepad, baseline, valueType, range);
        }

        /** @brief Resolves a button or wheel edge only after the router admits this pointer recipient. */
        BindingCaptureResult PointerBinding(const RawInputSnapshot &snapshot, const ActionValueType valueType) {
            if (const auto button = PressedButton(snapshot.pointer.buttons))
                return {BindingCaptureStatus::Captured, InputBinding{.kind = BindingControlKind::PointerButton,
                                                                     .pointerButton = static_cast<PointerButton>(*button),
                                                                     .requiredModifiers = snapshot.modifiers}};
            if (snapshot.pointer.wheelX != 0.0F)
                return {BindingCaptureStatus::Captured, InputBinding{.kind = BindingControlKind::PointerWheelX,
                                                                     .requiredModifiers = snapshot.modifiers,
                                                                     .scale = CaptureScale(snapshot.pointer.wheelX, valueType)}};
            if (snapshot.pointer.wheelY != 0.0F)
                return {BindingCaptureStatus::Captured, InputBinding{.kind = BindingControlKind::PointerWheelY,
                                                                     .requiredModifiers = snapshot.modifiers,
                                                                     .scale = CaptureScale(snapshot.pointer.wheelY, valueType)}};
            return {};
        }

        /** @brief Selects one typed control after lifecycle admission, with deterministic keyboard/pointer/gamepad priority. */
        BindingCaptureResult SnapshotBinding(const RawInputSnapshot &snapshot, std::vector<GamepadState> &baselines,
                                             const ActionValueType valueType, const RawAxisCaptureRange range, const bool routePointer) {
            for (std::size_t index = 1; index < snapshot.keyboard.size(); ++index)
                if (snapshot.keyboard[index].pressed)
                    return {BindingCaptureStatus::Captured, InputBinding{.kind = BindingControlKind::Key,
                                                                         .key = static_cast<Key>(index),
                                                                         .requiredModifiers = snapshot.modifiers}};
            if (routePointer) {
                if (const auto pointer = PointerBinding(snapshot, valueType); pointer.binding)
                    return pointer;
            }
            for (const auto &pad : snapshot.gamepads) {
                auto &baseline = *std::ranges::find(baselines, pad.id, &GamepadState::id);
                if (const auto binding = GamepadBinding(pad, baseline, valueType, range); binding.status != BindingCaptureStatus::Pending)
                    return binding;
            }
            return {};
        }
    }  // namespace

    /** @copydoc InputBindingCapture::InputBindingCapture */
    InputBindingCapture::InputBindingCapture(InputBindingCapture &&other) noexcept
        : routerIdentity_(std::exchange(other.routerIdentity_, nullptr)), routerLifetime_(std::move(other.routerLifetime_)),
          routing_(other.routing_), valueType_(other.valueType_), rawAxisRange_(other.rawAxisRange_), frame_(other.frame_),
          terminal_(std::exchange(other.terminal_, true)), baseline_(std::move(other.baseline_)) {}

    /** @copydoc InputBindingCapture::operator= */
    InputBindingCapture &InputBindingCapture::operator=(InputBindingCapture &&other) noexcept {
        if (this != &other) {
            routerIdentity_ = std::exchange(other.routerIdentity_, nullptr);
            routerLifetime_ = std::move(other.routerLifetime_);
            routing_ = other.routing_;
            valueType_ = other.valueType_;
            rawAxisRange_ = other.rawAxisRange_;
            frame_ = other.frame_;
            terminal_ = std::exchange(other.terminal_, true);
            baseline_ = std::move(other.baseline_);
        }
        return *this;
    }

    /** @copydoc InputBindingCapture::Create */
    Result<InputBindingCapture> InputBindingCapture::Create(const InputRouter &router, const InputContextToken &context,
                                                            const ActionId &action, const RawAxisCaptureRange rawAxisRange) {
        if (const auto owner = router.impl_->collection->Borrow(); owner.HasError())
            return Result<InputBindingCapture>::Failure(owner.ErrorValue());
        if (!router.IsContextActive(context))
            return Result<InputBindingCapture>::Failure(MakeError(Errors::CaptureInactiveContext));
        if (rawAxisRange > RawAxisCaptureRange::RestingPositiveOne)
            return Result<InputBindingCapture>::Failure(
                MakeError(Errors::ProfileValidationFailed, "Raw axis capture range is unsupported."));
        const auto descriptor = std::ranges::find(router.Actions(), action, &ActionDescriptor::id);
        if (descriptor == router.Actions().end())
            return Result<InputBindingCapture>::Failure(
                MakeError(Errors::ProfileValidationFailed, "Rebinding requires a registered action."));
        InputBindingCapture capture;
        capture.routerIdentity_ = &router;
        capture.routerLifetime_ = router.impl_->collection;
        capture.routing_ = router.RoutingState(context);
        capture.valueType_ = descriptor->valueType;
        capture.rawAxisRange_ = rawAxisRange;
        capture.frame_ = router.Snapshot().frame;
        const auto continuity = router.impl_->BindingContinuity(capture.routing_.contextIdentity);
        if (!continuity)
            return Result<InputBindingCapture>::Failure(MakeError(Errors::RoutingIdentityExhausted));
        capture.baseline_ = std::make_unique<Baseline>(router.Snapshot().gamepads, continuity);
        return Result<InputBindingCapture>::Success(std::move(capture));
    }

    /** @copydoc InputBindingCapture::Poll */
    BindingCaptureResult InputBindingCapture::Poll(InputRouter &router, const InputContextToken &context) {
        if (terminal_)
            return {BindingCaptureStatus::Cancelled, {}};
        const auto lifetime = routerLifetime_.lock();
        if (!lifetime || &router != routerIdentity_ || lifetime->Borrow().HasError()) {
            terminal_ = true;
            return {BindingCaptureStatus::Cancelled, {}};
        }
        const auto routing = router.RoutingState(context);
        const auto &snapshot = router.Snapshot();
        if (!router.IsContextActive(context) || !snapshot.window.focused || routing.contextIdentity != routing_.contextIdentity ||
            routing.configurationRevision != routing_.configurationRevision || routing.assignmentRevision != routing_.assignmentRevision ||
            router.impl_->BindingContinuity(routing.contextIdentity) != baseline_->continuity ||
            !SameGamepadLayout(snapshot, baseline_->gamepads)) {
            terminal_ = true;
            router.FinishBindingCapture();
            return {BindingCaptureStatus::Cancelled, {}};
        }
        if (snapshot.frame == frame_)
            return {};
        frame_ = snapshot.frame;
        const bool routePointer = router.impl_->MayRoutePointer(routing.contextIdentity);
        const auto binding = SnapshotBinding(snapshot, baseline_->gamepads, valueType_, rawAxisRange_, routePointer);
        terminal_ = binding.status != BindingCaptureStatus::Pending;
        if (terminal_)
            router.FinishBindingCapture();
        return binding;
    }
}  // namespace Horo::Input
