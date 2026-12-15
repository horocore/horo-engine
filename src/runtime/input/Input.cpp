#include "Horo/Runtime/Input.h"

#include "Horo/Foundation/Utf8.h"
#include "InputAccessibilityProfile.h"
#include "InputAxisProcessing.h"
#include "InputErrors.h"
#include "InputGyroscope.h"
#include "InputRouterInternal.h"

#include <algorithm>
#include <bitset>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <format>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <optional>
#include <stdexcept>
#include <unordered_set>
#include <utility>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace Horo::Input {
    namespace {
        template <typename Enum> constexpr std::size_t Index(Enum value) noexcept {
            return static_cast<std::size_t>(value);
        }

        /** @brief Advances a revision without recycling exhausted identities. */
        void AdvanceRevision(std::uint64_t &revision) noexcept {
            if (revision != 0)
                revision = revision == std::numeric_limits<std::uint64_t>::max() ? 0 : revision + 1;
        }

        float ApplyDeadzone(float value, const InputBinding &binding) noexcept {
            using enum DeadzoneKind;
            if (!std::isfinite(value))
                return 0.0F;
            value = Detail::NormalizeAxisRange(value, binding.deadzoneKind);
            const float deadzone = binding.deadzone;  // Binding validation enforces [0, 1).
            if (binding.deadzoneKind == Threshold)
                return std::abs(value) >= deadzone ? value : 0.0F;
            if (binding.deadzoneKind == Axial || binding.deadzoneKind == Radial || Detail::IsUnipolarAxisPolicy(binding.deadzoneKind)) {
                if (std::abs(value) <= deadzone)
                    return 0.0F;
                return std::copysign((std::abs(value) - deadzone) / (1.0F - deadzone), value);
            }
            return std::clamp(value, -1.0F, 1.0F);
        }

        bool IsControlSupported(const InputBinding &binding) noexcept {
            // Profile storage writes every control field, including the inactive ones after a rebind.
            if (binding.key >= Key::Count || binding.pointerButton >= PointerButton::Count ||
                binding.gamepadButton >= GamepadButton::Count || binding.gamepadAxis >= GamepadAxis::Count || binding.rawControl >= 256)
                return false;
            using enum BindingControlKind;
            switch (binding.kind) {
                case Key:
                    return binding.key != Key::Unknown;
                case PointerButton:
                case PointerWheelX:
                case PointerWheelY:
                case GamepadButton:
                case GamepadAxis:
                case RawGamepadButton:
                case RawGamepadAxis:
                    return true;
                case GyroscopeAxis:
                    return binding.gyroscope.IsValid();
            }
            return false;
        }

        bool IsReservedShortcut(const InputBinding &binding) noexcept {
            using enum Key;
            if (binding.kind != BindingControlKind::Key)
                return false;
            const ModifierState mods = binding.requiredModifiers;
            return (mods.command && !mods.control && !mods.alt && (binding.key == Q || binding.key == W)) ||
                   (mods.alt && binding.key == F4) || (mods.control && mods.alt && binding.key == Delete);
        }

        bool HasValidChordSize(const InputBinding &binding) noexcept {
            return binding.chordSize <= binding.chord.size();
        }

        /** @brief Determines whether physically held modifiers can be extended by a sequential latch. */
        bool ContainsModifiers(const ModifierState &superset, const ModifierState &subset) noexcept {
            return (!subset.control || superset.control) && (!subset.shift || superset.shift) && (!subset.alt || superset.alt) &&
                   (!subset.command || superset.command);
        }

        /** @brief Includes sticky-versus-physical overlap without treating two distinct exact sticky chords as equal. */
        bool RequiredModifiersOverlap(const InputBinding &left, const InputBinding &right) noexcept {
            if (left.requiredModifiers == right.requiredModifiers)
                return true;
            if (left.accessibility.stickyModifiers && !right.accessibility.stickyModifiers)
                return ContainsModifiers(left.requiredModifiers, right.requiredModifiers);
            if (right.accessibility.stickyModifiers && !left.accessibility.stickyModifiers)
                return ContainsModifiers(right.requiredModifiers, left.requiredModifiers);
            return false;
        }

        /** @brief Compares only the physical identity selected by the control kind; inactive union-like fields cannot hide conflicts. */
        bool SameControlIdentity(const InputBinding &left, const InputBinding &right) noexcept {
            if (left.kind != right.kind)
                return false;
            using enum BindingControlKind;
            switch (left.kind) {
                case Key:
                    return left.key == right.key;
                case PointerButton:
                    return left.pointerButton == right.pointerButton;
                case GamepadButton:
                    return left.gamepadButton == right.gamepadButton;
                case GamepadAxis:
                    return left.gamepadAxis == right.gamepadAxis;
                case RawGamepadButton:
                case RawGamepadAxis:
                    return left.rawControl == right.rawControl;
                case GyroscopeAxis:
                    return left.gyroscope.source == right.gyroscope.source && left.gyroscope.axis == right.gyroscope.axis;
                case PointerWheelX:
                case PointerWheelY:
                    return true;
            }
            return false;
        }

        /** @brief Tests bounded chord membership, matching routing's order-independent held-key checks. */
        bool ContainsChord(const InputBinding &larger, const InputBinding &smaller) noexcept {
            return std::all_of(smaller.chord.begin(), smaller.chord.begin() + smaller.chordSize, [&](const Key key) {
                return std::find(larger.chord.begin(), larger.chord.begin() + larger.chordSize, key) !=
                       larger.chord.begin() + larger.chordSize;
            });
        }

        bool SameTransition(const InputBinding &left, const InputBinding &right) noexcept {
            if (!HasValidChordSize(left) || !HasValidChordSize(right))
                return false;
            return SameControlIdentity(left, right) && left.requiredModifiers == right.requiredModifiers && ContainsChord(left, right) &&
                   ContainsChord(right, left);
        }

        bool ChordsOverlap(const InputBinding &left, const InputBinding &right) noexcept {
            if (!HasValidChordSize(left) || !HasValidChordSize(right))
                return false;
            if (!SameControlIdentity(left, right) || !RequiredModifiersOverlap(left, right))
                return false;
            return ContainsChord(left, right) || ContainsChord(right, left);
        }

        bool SameAnalogAxis(const InputBinding &left, const InputBinding &right) noexcept {
            if (left.kind != right.kind || !RequiredModifiersOverlap(left, right))
                return false;
            using enum BindingControlKind;
            if (left.kind == GamepadAxis)
                return left.gamepadAxis == right.gamepadAxis;
            if (left.kind == RawGamepadAxis)
                return left.rawControl == right.rawControl;
            if (left.kind == GyroscopeAxis)
                return left.gyroscope.source == right.gyroscope.source && left.gyroscope.axis == right.gyroscope.axis;
            if (left.kind == PointerWheelX || left.kind == PointerWheelY)
                return true;
            return false;
        }

        struct BindingEvaluationResult {
            float axis{0.0F};
            ButtonState state{};
            std::optional<GamepadDeviceId> device;
        };

        /** @brief Applies scalar filtering to a normalized physical rate/axis; radial filtering waits for the assembled vector. */
        float ResolveAnalogAxis(const float rawAxis, const InputBinding &binding) noexcept {
            if (!std::isfinite(rawAxis))
                return 0.0F;
            return binding.deadzoneKind == DeadzoneKind::Radial ? std::clamp(rawAxis, -1.0F, 1.0F) : ApplyDeadzone(rawAxis, binding);
        }

        /** @brief Derives pressed/released edges for a digital control driven by an analog axis. */
        ButtonState DigitalStateFromAxis(const float current, const float previous, const float threshold) noexcept {
            ButtonState state;
            state.down = current != 0.0F && std::abs(current) >= threshold;
            const bool previousDown = previous != 0.0F && std::abs(previous) >= threshold;
            state.pressed = state.down && !previousDown;
            state.released = !state.down && previousDown;
            return state;
        }

        /** @brief Resolves the previous-frame value of a gamepad axis, tolerating missing or shrunken snapshots. */
        float PreviousAxisValue(const RawInputSnapshot *previousSnapshot, const GamepadDeviceId padId, const std::size_t controlIndex,
                                const InputBinding &binding, const bool raw) noexcept {
            const GamepadState *previous = previousSnapshot != nullptr ? previousSnapshot->FindGamepad(padId) : nullptr;
            if (previous == nullptr)
                return 0.0F;
            if (raw)
                return controlIndex < previous->rawAxes.size() ? ResolveAnalogAxis(previous->rawAxes[controlIndex], binding) : 0.0F;
            return controlIndex < previous->axes.size() ? ResolveAnalogAxis(previous->axes[controlIndex], binding) : 0.0F;
        }

        BindingEvaluationResult EvaluateBindingOnPad(const InputBinding &binding, const GamepadState &pad,
                                                     const RawInputSnapshot *previousSnapshot) noexcept {
            using enum BindingControlKind;
            switch (binding.kind) {
                case GamepadButton: {
                    const ButtonState state = pad.buttons[Index(binding.gamepadButton)];
                    return {state.down ? 1.0F : 0.0F, state};
                }
                case GamepadAxis: {
                    const float axis = ResolveAnalogAxis(pad.axes[Index(binding.gamepadAxis)], binding);
                    const float previous = PreviousAxisValue(previousSnapshot, pad.id, Index(binding.gamepadAxis), binding, false);
                    return {axis, DigitalStateFromAxis(axis, previous, binding.digitalThreshold)};
                }
                case RawGamepadButton: {
                    if (binding.rawControl >= pad.rawButtons.size())
                        break;
                    const ButtonState state = pad.rawButtons[binding.rawControl];
                    return {state.down ? 1.0F : 0.0F, state};
                }
                case RawGamepadAxis: {
                    if (binding.rawControl >= pad.rawAxes.size())
                        break;
                    const float axis = ResolveAnalogAxis(pad.rawAxes[binding.rawControl], binding);
                    const float previous = PreviousAxisValue(previousSnapshot, pad.id, binding.rawControl, binding, true);
                    return {axis, DigitalStateFromAxis(axis, previous, binding.digitalThreshold)};
                }
                case GyroscopeAxis: {
                    if (binding.gyroscope.source != GyroscopeSource::Gamepad)
                        break;
                    const float axis = ResolveAnalogAxis(Detail::ReadGyroscopeAxis(pad.gyroscope, binding.gyroscope), binding);
                    const auto *previousPad = previousSnapshot ? previousSnapshot->FindGamepad(pad.id) : nullptr;
                    const float previous =
                        previousPad ? ResolveAnalogAxis(Detail::ReadGyroscopeAxis(previousPad->gyroscope, binding.gyroscope), binding)
                                    : 0.0F;
                    return {axis, DigitalStateFromAxis(axis, previous, binding.digitalThreshold)};
                }
                default:
                    break;
            }
            return {};
        }

        /** @brief Stable per-control identifier used to dedupe pressed transitions across actions. */
        std::uint64_t GamepadControlId(const InputBinding &binding) noexcept {
            using enum BindingControlKind;
            switch (binding.kind) {
                case GamepadButton:
                    return Index(binding.gamepadButton);
                case RawGamepadButton:
                case RawGamepadAxis:
                    return binding.rawControl;
                case GyroscopeAxis:
                    return Index(binding.gyroscope.axis);
                default:
                    return Index(binding.gamepadAxis);
            }
        }

        BindingEvaluationResult EvaluateGamepadBinding(const InputBinding &binding, const RawInputSnapshot &snapshot,
                                                       const RawInputSnapshot *previousSnapshot, const InputDeviceAssignments &assignments,
                                                       const std::array<std::optional<GamepadDeviceId>, 256> &previousPlayerDevices,
                                                       const std::optional<PlayerId> &player,
                                                       GamepadTransitions &consumedGamepadTransitions, const bool consume = true,
                                                       const std::optional<GamepadDeviceId> preferred = std::nullopt) {
            BindingEvaluationResult result;
            for (const GamepadState &pad : snapshot.gamepads) {
                if (preferred && pad.id != *preferred)
                    continue;
                if (player.has_value() && assignments.PlayerFor(pad.id) != player)
                    continue;
                result = EvaluateBindingOnPad(binding, pad, previousSnapshot);
                result.device = pad.id;
                if (consume && result.state.pressed &&
                    !consumedGamepadTransitions.Consume({pad.id, binding.kind, GamepadControlId(binding)}))
                    result.state.pressed = false;
                if (result.axis != 0.0F || result.state.pressed || result.state.released)
                    break;
            }
            if (previousSnapshot)
                for (const auto &previous : previousSnapshot->gamepads) {
                    if (snapshot.FindGamepad(previous.id) || (player && previousPlayerDevices[*player] != previous.id))
                        continue;
                    result.state.released = result.state.released || EvaluateBindingOnPad(binding, previous, nullptr).state.down;
                }
            return result;
        }
    }  // namespace

    bool BindingValidationReport::IsValid() const noexcept {
        return std::ranges::none_of(diagnostics, &BindingDiagnostic::blocking);
    }

    namespace {
        /** @brief Transparent hasher so string-like lookups avoid constructing temporary strings. */
        struct StringViewHash {
            using is_transparent = void;

            std::size_t operator()(const std::string_view value) const noexcept {
                return std::hash<std::string_view>{}(value);
            }
        };

        void ValidateBinding(BindingValidationReport &report, const ActionId &action, const InputBinding &binding,
                             std::string_view invalidDeadzoneMessage, std::string_view unsupportedControlMessage,
                             std::string_view reservedShortcutMessage) {
            using enum BindingDiagnosticCode;
            if (!binding.accessibility.IsValid())
                report.diagnostics.emplace_back(InvalidAccessibility, action,
                                                "Binding accessibility policy has invalid bounded durations.");
            if (!binding.gyroscope.IsValid() ||
                (binding.kind != BindingControlKind::GyroscopeAxis && binding.gyroscope != GyroscopeBindingPolicy{}))
                report.diagnostics.emplace_back(UnsupportedControl, action, "Gyroscope calibration is invalid for this binding.");
            if (!std::isfinite(binding.deadzone) || binding.deadzone < 0.0F || binding.deadzone >= 1.0F)
                report.diagnostics.emplace_back(InvalidDeadzone, action, std::string(invalidDeadzoneMessage));
            if (binding.chordSize > binding.chord.size())
                report.diagnostics.emplace_back(AmbiguousChord, action, "Binding chord exceeds the supported bounded size.");
            else if (std::any_of(binding.chord.begin(), binding.chord.begin() + binding.chordSize, [](const Key key) {
                return key <= Key::Unknown || key >= Key::Count;
            }))
                report.diagnostics.emplace_back(UnsupportedControl, action, "Binding chord references an unsupported key.");
            if (binding.deadzoneKind > DeadzoneKind::UnipolarFromPositiveOne)
                report.diagnostics.emplace_back(InvalidDeadzone, action, "Binding deadzone policy is unsupported.");
            if (Detail::IsUnipolarAxisPolicy(binding.deadzoneKind) && binding.kind != BindingControlKind::RawGamepadAxis)
                report.diagnostics.emplace_back(InvalidDeadzone, action, "Unipolar range policies require a raw gamepad axis.");
            if (!IsControlSupported(binding))
                report.diagnostics.emplace_back(UnsupportedControl, action, std::string(unsupportedControlMessage));
            if (IsReservedShortcut(binding))
                report.diagnostics.emplace_back(ReservedShortcut, action, std::string(reservedShortcutMessage));
            if (!std::isfinite(binding.scale) || !std::isfinite(binding.digitalThreshold) || binding.digitalThreshold < 0.0F ||
                binding.digitalThreshold > 1.0F || binding.component > 1)
                report.diagnostics.emplace_back(UnsupportedControl, action, "Binding scale, threshold, or component is invalid.");
        }

        template <typename Bindings, typename MessageFn>
        void ReportDuplicateTransitions(BindingValidationReport &report, const ActionId &action, const Bindings &bindings,
                                        MessageFn &&makeMessage) {
            std::optional<std::string> message;
            for (std::size_t i = 0; i + 1 < bindings.size(); ++i) {
                for (std::size_t j = i + 1; j < bindings.size(); ++j) {
                    const bool same = SameTransition(bindings[i], bindings[j]);
                    const bool stickyOverlap =
                        bindings[i].requiredModifiers != bindings[j].requiredModifiers && ChordsOverlap(bindings[i], bindings[j]);
                    if (!same && !stickyOverlap)
                        continue;
                    if (!message)
                        message = std::forward<MessageFn>(makeMessage)();
                    report.diagnostics.emplace_back(same ? BindingDiagnosticCode::DuplicateBinding : BindingDiagnosticCode::AmbiguousChord,
                                                    action, *message);
                }
            }
        }

        void ValidateOverrides(BindingValidationReport &report, const InputBindingProfile &profile,
                               const std::span<const ActionDescriptor> actions) {
            using enum BindingDiagnosticCode;
            std::unordered_set<std::string, StringViewHash, std::equal_to<>> overriddenActions;
            for (const BindingOverride &overrideValue : profile.overrides) {
                if (const auto action = std::ranges::find(actions, overrideValue.action, &ActionDescriptor::id); action == actions.end()) {
                    report.diagnostics.emplace_back(InvalidAction, overrideValue.action,
                                                    std::format("Binding override references unknown action '{}'.",
                                                                overrideValue.action.Value()));
                    continue;
                }
                if (!overriddenActions.insert(overrideValue.action.Value()).second)
                    report.diagnostics.emplace_back(DuplicateBinding, overrideValue.action,
                                                    std::format("The profile contains more than one override for action '{}'.",
                                                                overrideValue.action.Value()));
                if (overrideValue.bindings.size() > 64) {
                    report.diagnostics.emplace_back(MalformedProfile, overrideValue.action,
                                                    "An input action override exceeds 64 bindings.");
                    continue;
                }
                for (const InputBinding &binding : overrideValue.bindings)
                    ValidateBinding(report, overrideValue.action, binding, "Binding deadzone must be in [0, 1).",
                                    "Binding references an unsupported control.", "Binding is reserved by the operating system.");
                ReportDuplicateTransitions(report, overrideValue.action, overrideValue.bindings, [&overrideValue] {
                    return std::format("Action '{}' override contains a duplicate binding on the same trigger.",
                                       overrideValue.action.Value());
                });
            }
        }

        struct EffectiveBinding {
            const ActionDescriptor *action;
            const InputBinding *binding;
        };

        void ApplyRadialDeadzone(ActionValue &value, const float radialDeadzone) {
            const float magnitude = std::sqrt(value.x * value.x + value.y * value.y);
            if (magnitude <= radialDeadzone || magnitude <= std::numeric_limits<float>::epsilon()) {
                value.y = 0.0F;
                value.x = 0.0F;
            } else {
                const float remapped = std::min(1.0F, (magnitude - radialDeadzone) / (1.0F - radialDeadzone));
                value.x = value.x / magnitude * remapped;
                value.y = value.y / magnitude * remapped;
            }
        }

        /** @brief Identifies normalized gamepad axes that contribute to the assembled radial vector. */
        bool IsRadialGamepadAxis(const InputBinding &binding) noexcept {
            return binding.deadzoneKind == DeadzoneKind::Radial &&
                   (binding.kind == BindingControlKind::GamepadAxis || binding.kind == BindingControlKind::RawGamepadAxis);
        }

        /** @brief Bounds a vector whose strictest contributing binding is the candidate.
         * A radial gamepad axis with matching modifiers and a subset of the candidate's chord always
         * enables radial filtering, even at zero scale or without an assigned pad. A stricter binding
         * cannot add deflection without raising the threshold.
         */
        bool CanReachRadialThreshold(const InputBinding &candidate, const std::span<const InputBinding> bindings) noexcept {
            if (!HasValidChordSize(candidate))
                return false;
            double maximumX{};
            double maximumY{};
            float threshold = candidate.deadzone;
            bool radialRequired = false;
            for (const auto &binding : bindings) {
                if (binding.requiredModifiers != candidate.requiredModifiers)
                    continue;
                if (IsRadialGamepadAxis(binding) && HasValidChordSize(binding) && ContainsChord(candidate, binding)) {
                    radialRequired = true;
                    threshold = std::max(threshold, binding.deadzone);
                }
                if (binding.deadzone > candidate.deadzone)
                    continue;
                auto &limit = binding.component == 0 ? maximumX : maximumY;
                limit = std::min(1.0, limit + std::abs(binding.scale));
            }
            if (!radialRequired)
                return true;
            ActionValue reach{};
            reach.x = static_cast<float>(maximumX);
            reach.y = static_cast<float>(maximumY);
            ApplyRadialDeadzone(reach, threshold);
            return reach.x != 0.0F || reach.y != 0.0F;
        }

        /** @brief Accounts for the wheel's one-impulse ledger and the profile's binding order. */
        bool HasDigitalActivation(const std::span<const InputBinding> bindings) noexcept {
            using enum BindingControlKind;
            for (std::size_t index = 0; index < bindings.size(); ++index) {
                const auto &binding = bindings[index];
                if (binding.kind != PointerWheelX && binding.kind != PointerWheelY)
                    return true;
                // Every wheel impulse starts a fresh press. A timed hold consumes it but cannot complete.
                if (binding.accessibility.digital.holdMicroseconds != 0 || !HasValidChordSize(binding))
                    continue;
                const bool consumed = std::ranges::any_of(bindings.first(index), [&](const InputBinding &earlier) {
                    return earlier.kind == binding.kind && earlier.requiredModifiers == binding.requiredModifiers &&
                           earlier.accessibility.stickyModifiers == binding.accessibility.stickyModifiers && HasValidChordSize(earlier) &&
                           ContainsChord(binding, earlier);
                });
                if (!consumed)
                    return true;
            }
            return false;
        }

        /** @brief Rejects only proven silent mappings. A diagonal requires simultaneously eligible components. */
        bool HasEffectiveBinding(const ActionValueType type, const std::span<const InputBinding> bindings) noexcept {
            if (type == ActionValueType::Digital)
                return HasDigitalActivation(bindings);
            for (const auto &binding : bindings) {
                if (binding.scale == 0.0F)
                    continue;
                // Only wheel deltas can exceed one. Gyroscope rates saturate at the calibrated full scale.
                using enum BindingControlKind;
                if (type != ActionValueType::Axis2D || binding.kind == PointerWheelX || binding.kind == PointerWheelY ||
                    CanReachRadialThreshold(binding, bindings))
                    return true;
            }
            return false;
        }

        void AppendEffectiveBindings(BindingValidationReport &report, std::vector<EffectiveBinding> &effective,
                                     const ActionDescriptor &action, const std::vector<InputBinding> &bindings) {
            using enum BindingDiagnosticCode;
            const bool usesAccessibility = std::ranges::any_of(bindings, [](const auto &binding) {
                return binding.accessibility.IsEnabled();
            });
            if (usesAccessibility &&
                (bindings.size() > MaximumAccessibilityBindingsPerAction || action.id.Value().size() > MaximumAccessibilityActionIdBytes))
                report.diagnostics.emplace_back(InvalidAccessibility, action.id,
                                                "Accessibility mapping exceeds its bounded action identity or binding inventory.");
            if (action.required && !HasEffectiveBinding(action.valueType, bindings))
                report.diagnostics.emplace_back(RequiredActionUnbound, action.id,
                                                std::format("Required action '{}' has no effective binding in context '{}'.",
                                                            action.id.Value(), action.context.Value()));
            for (const InputBinding &binding : bindings) {
                if (binding.kind == BindingControlKind::GyroscopeAxis && action.valueType == ActionValueType::Digital)
                    report.diagnostics.emplace_back(UnsupportedControl, action.id, "Gyroscope bindings require an analog rate action.");
                if (binding.accessibility.IsEnabled() && action.valueType != ActionValueType::Digital)
                    report.diagnostics.emplace_back(InvalidAccessibility, action.id,
                                                    "Accessibility toggle, hold, repeat and sticky policies require a digital action.");
                ValidateBinding(report, action.id, binding, "Action binding deadzone must be in [0, 1).",
                                "Action references an unsupported control.", "Action uses an operating-system-reserved shortcut.");
                if ((action.valueType == ActionValueType::Digital || action.valueType == ActionValueType::Axis1D) && binding.component != 0)
                    report.diagnostics.emplace_back(DeviceExclusivityViolation, action.id,
                                                    std::format("Binding on action '{}' specifies component {}, but digital and 1D "
                                                                "actions require component 0.",
                                                                action.id.Value(), binding.component));
            }
            ReportDuplicateTransitions(report, action.id, bindings, [&action] {
                return std::format("Action '{}' contains a duplicate binding on the same trigger.", action.id.Value());
            });
            effective.reserve(effective.size() + bindings.size());
            for (const InputBinding &binding : bindings)
                effective.push_back({&action, &binding});
        }

        void ReportEffectiveBindingConflict(BindingValidationReport &report, const EffectiveBinding &left, const EffectiveBinding &right) {
            using enum BindingDiagnosticCode;
            if (left.action->id == right.action->id || left.action->context != right.action->context)
                return;

            const BindingControlKind kind = left.binding->kind;
            if (const bool analog = kind == BindingControlKind::GamepadAxis || kind == BindingControlKind::RawGamepadAxis ||
                                    kind == BindingControlKind::PointerWheelX || kind == BindingControlKind::PointerWheelY ||
                                    kind == BindingControlKind::GyroscopeAxis;
                analog) {
                if (!SameAnalogAxis(*left.binding, *right.binding))
                    return;
                report.diagnostics.emplace_back(DeviceExclusivityViolation, right.action->id,
                                                std::format("Action '{}' and action '{}' in context '{}' have an exclusive device "
                                                            "binding conflict on the same axis.",
                                                            right.action->id.Value(), left.action->id.Value(),
                                                            right.action->context.Value()));
                return;
            }
            if (SameTransition(*left.binding, *right.binding)) {
                report.diagnostics.emplace_back(DuplicateBinding, right.action->id,
                                                std::format("Action '{}' conflicts with action '{}' in context '{}' on the same trigger.",
                                                            right.action->id.Value(), left.action->id.Value(),
                                                            right.action->context.Value()));
                return;
            }
            if (ChordsOverlap(*left.binding, *right.binding))
                report.diagnostics.emplace_back(AmbiguousChord, right.action->id,
                                                std::format("Action '{}' chord overlaps action '{}' in context '{}'.",
                                                            right.action->id.Value(), left.action->id.Value(),
                                                            right.action->context.Value()));
        }

        void ValidateEffectiveBindings(BindingValidationReport &report, const InputBindingProfile &profile,
                                       const std::span<const ActionDescriptor> actions) {
            using enum BindingDiagnosticCode;
            std::vector<EffectiveBinding> effective;
            std::unordered_set<std::string, StringViewHash, std::equal_to<>> actionIds;
            for (const ActionDescriptor &action : actions) {
                if (!action.id.IsValid()) {
                    report.diagnostics.emplace_back(InvalidAction, action.id, "Action descriptor contains an empty action ID.");
                    continue;
                }
                if (!actionIds.insert(action.id.Value()).second) {
                    report.diagnostics.emplace_back(InvalidAction, action.id,
                                                    std::format("Action map contains more than one descriptor for action ID '{}'.",
                                                                action.id.Value()));
                    continue;
                }
                if (!action.context.IsValid()) {
                    report.diagnostics.emplace_back(AmbiguousContext, action.id,
                                                    std::format("Action '{}' has an invalid or empty context ID.", action.id.Value()));
                    continue;
                }

                const auto overrideValue = std::ranges::find(profile.overrides, action.id, &BindingOverride::action);
                const std::vector<InputBinding> &bindings =
                    overrideValue == profile.overrides.end() ? action.defaultBindings : overrideValue->bindings;
                AppendEffectiveBindings(report, effective, action, bindings);
            }
            for (std::size_t i = 0; i < effective.size(); ++i)
                for (std::size_t j = i + 1; j < effective.size(); ++j)
                    ReportEffectiveBindingConflict(report, effective[i], effective[j]);
        }
    }  // namespace

    BindingValidationReport ValidateBindingProfile(const std::span<const ActionDescriptor> actions, const InputBindingProfile &profile) {
        BindingValidationReport report;
        if (profile.schemaVersion != CurrentInputBindingProfileSchema)
            report.diagnostics.emplace_back(BindingDiagnosticCode::InvalidSchema, ActionId{}, "Unsupported input profile schema.");
        if (profile.profileId.empty() || profile.profileId.size() > 256 || !IsValidUtf8ScalarSequence(profile.profileId))
            report.diagnostics.emplace_back(BindingDiagnosticCode::InvalidSchema, ActionId{},
                                            "Input profile identity must be valid UTF-8 with 1 to 256 bytes.");
        if (profile.overrides.size() > 4096) {
            report.diagnostics.emplace_back(BindingDiagnosticCode::MalformedProfile, ActionId{},
                                            "Input profile exceeds 4096 action overrides.");
            return report;
        }
        ValidateOverrides(report, profile, actions);
        ValidateEffectiveBindings(report, profile, actions);
        return report;
    }

    namespace {
        /** @brief Validates bounded profile contents before serialization or layer replacement. */
        Result<void> ValidateStoredProfile(const InputBindingProfile &profile) {
            if (profile.profileId.size() > 256 || !IsValidUtf8ScalarSequence(profile.profileId) || profile.overrides.size() > 4096)
                return Result<void>::Failure(MakeError(Errors::ProfileMalformed, "Input profile exceeds its storage bounds."));
            std::unordered_set<std::string> actions;
            BindingValidationReport validation;
            for (const BindingOverride &entry : profile.overrides) {
                if (!entry.action.IsValid() || !IsValidUtf8ScalarSequence(entry.action.Value()) ||
                    !actions.insert(entry.action.Value()).second || entry.bindings.size() > 64)
                    return Result<void>::Failure(
                        MakeError(Errors::ProfileMalformed, "Input profile has invalid or duplicate action overrides."));
                for (const InputBinding &binding : entry.bindings)
                    ValidateBinding(validation, entry.action, binding, "Invalid binding deadzone.", "Unsupported binding control.",
                                    "Binding is reserved by the operating system.");
            }
            if (!validation.IsValid())
                return Result<void>::Failure(MakeError(Errors::ProfileValidationFailed, validation.diagnostics.front().message));
            return Result<void>::Success();
        }
    }  // namespace

    Result<InputBindingProfile> MergeBindingProfiles(const InputBindingProfile &lower, const InputBindingProfile &higher) {
        if (lower.schemaVersion != CurrentInputBindingProfileSchema || higher.schemaVersion != CurrentInputBindingProfileSchema)
            return Result<InputBindingProfile>::Failure(
                MakeError(Errors::ProfileInvalidSchema, "Cannot merge profiles with an unsupported schema."));
        for (const InputBindingProfile *profile : {&lower, &higher})
            if (const auto valid = ValidateStoredProfile(*profile); valid.HasError())
                return Result<InputBindingProfile>::Failure(valid.ErrorValue());
        InputBindingProfile merged = lower;
        merged.profileId = higher.profileId.empty() ? lower.profileId : higher.profileId;
        for (const BindingOverride &overrideValue : higher.overrides) {
            const auto existing = std::ranges::find(merged.overrides, overrideValue.action, &BindingOverride::action);
            if (existing == merged.overrides.end()) {
                if (merged.overrides.size() == 4096)
                    return Result<InputBindingProfile>::Failure(
                        MakeError(Errors::ProfileMalformed, "Composed input profile exceeds 4096 action overrides."));
                merged.overrides.push_back(overrideValue);
            } else
                *existing = overrideValue;
        }
        return Result<InputBindingProfile>::Success(std::move(merged));
    }

    namespace {
        InputBinding BindingFromJson(const nlohmann::json &json);

        /** @brief Reads an unsigned schema integer before any narrowing conversion can change its identity. */
        std::uint32_t ProfileInteger(const nlohmann::json &value, const std::uint64_t maximum) {
            if (!value.is_number_integer() || (!value.is_number_unsigned() && value.get<std::int64_t>() < 0) ||
                value.get<std::uint64_t>() > maximum)
                throw std::invalid_argument("Input profile integer is outside its supported range.");
            return value.get<std::uint32_t>();
        }

        /** @brief Rejects unsupported optional integers while retaining schema-1 defaults for absent fields. */
        std::uint32_t ProfileInteger(const nlohmann::json &object, const char *key, const std::uint64_t maximum,
                                     const std::uint32_t fallback = 0) {
            const auto found = object.find(key);
            return found == object.end() ? fallback : ProfileInteger(*found, maximum);
        }

        /** @brief Rejects unknown/coerced control kinds before the byte-sized enum can narrow them. */
        bool HasCanonicalBindingKind(const nlohmann::json &binding) {
            if (!binding.is_object())
                return false;
            const auto kind = binding.find("kind");
            return kind != binding.end() && kind->is_number_integer() && *kind >= 0 &&
                   *kind <= static_cast<unsigned>(BindingControlKind::GyroscopeAxis);
        }

        /** @brief Parses the overrides array of a profile document, enforcing per-entry shape limits. */
        Result<std::vector<BindingOverride>> ParseOverrides(const nlohmann::json &json, const std::uint32_t sourceSchema) {
            constexpr std::size_t maximumOverrides = 4096;
            constexpr std::size_t maximumBindingsPerAction = MaximumAccessibilityBindingsPerAction;
            const auto &overrides = json.at("overrides");
            if (!overrides.is_array() || overrides.size() > maximumOverrides)
                return Result<std::vector<BindingOverride>>::Failure(
                    MakeError(Errors::ProfileMalformed, "Input profile override count is invalid."));
            std::vector<BindingOverride> parsed;
            parsed.reserve(overrides.size());
            for (const auto &entry : overrides) {
                BindingOverride overrideValue{.action = ActionId{entry.at("action").get<std::string>()}};
                const auto &bindings = entry.at("bindings");
                if (!bindings.is_array() || bindings.size() > maximumBindingsPerAction)
                    return Result<std::vector<BindingOverride>>::Failure(
                        MakeError(Errors::ProfileMalformed, "Input profile binding count is invalid."));
                for (const auto &binding : bindings) {
                    if (!HasCanonicalBindingKind(binding))
                        return Result<std::vector<BindingOverride>>::Failure(
                            MakeError(Errors::ProfileMalformed, "Input binding control kind is malformed or unsupported."));
                    auto accessibility = Detail::DecodeBindingAccessibility(binding, sourceSchema);
                    if (accessibility.HasError())
                        return Result<std::vector<BindingOverride>>::Failure(accessibility.ErrorValue());
                    auto parsedBinding = BindingFromJson(binding);
                    auto gyroscope = Detail::DecodeGyroscopeBinding(binding, parsedBinding.kind, sourceSchema);
                    if (gyroscope.HasError())
                        return Result<std::vector<BindingOverride>>::Failure(gyroscope.ErrorValue());
                    parsedBinding.gyroscope = std::move(gyroscope).Value();
                    parsedBinding.accessibility = std::move(accessibility).Value();
                    overrideValue.bindings.push_back(std::move(parsedBinding));
                }
                parsed.push_back(std::move(overrideValue));
            }
            return Result<std::vector<BindingOverride>>::Success(std::move(parsed));
        }
    }  // namespace

    namespace {
        /** @brief Encodes the canonical typed binding, including all accessibility policy fields. */
        void to_json(nlohmann::json &json, const InputBinding &binding) {
            json = {{"kind", static_cast<int>(binding.kind)},
                    {"key", static_cast<int>(binding.key)},
                    {"pointerButton", static_cast<int>(binding.pointerButton)},
                    {"gamepadButton", static_cast<int>(binding.gamepadButton)},
                    {"gamepadAxis", static_cast<int>(binding.gamepadAxis)},
                    {"rawControl", binding.rawControl},
                    {"scale", binding.scale},
                    {"component", binding.component},
                    {"deadzoneKind", static_cast<int>(binding.deadzoneKind)},
                    {"deadzone", binding.deadzone},
                    {"digitalThreshold", binding.digitalThreshold},
                    {"accessibility", Detail::EncodeBindingAccessibility(binding.accessibility)},
                    {"chordSize", binding.chordSize},
                    {"modifiers",
                     {{"control", binding.requiredModifiers.control},
                      {"shift", binding.requiredModifiers.shift},
                      {"alt", binding.requiredModifiers.alt},
                      {"command", binding.requiredModifiers.command}}}};
            std::vector<int> chord;
            for (std::size_t i = 0; i < binding.chordSize; ++i)
                chord.push_back(static_cast<int>(binding.chord[i]));
            json["chord"] = chord;
            if (binding.kind == BindingControlKind::GyroscopeAxis)
                json["gyroscope"] = Detail::EncodeGyroscopeBinding(binding.gyroscope);
        }

        /** @brief Checks the wire value before rounding can mask an out-of-range binding setting. */
        float ProfileFloat(const nlohmann::json &json, const char *key, const float fallback, const double minimum, const double maximum) {
            const auto field = json.find(key);
            if (field == json.end())
                return fallback;
            if (!field->is_number())
                throw std::invalid_argument("Input binding setting must be numeric.");
            const double value = field->get<double>();
            if (!std::isfinite(value) || value < minimum || value > maximum)
                throw std::invalid_argument("Input binding setting is out of range.");
            return static_cast<float>(value);
        }

        InputBinding BindingFromJson(const nlohmann::json &json) {
            InputBinding binding;
            binding.kind = static_cast<BindingControlKind>(ProfileInteger(json.at("kind"), Index(BindingControlKind::GyroscopeAxis)));
            binding.key = static_cast<Key>(ProfileInteger(json, "key", Index(Key::Count) - 1));
            binding.pointerButton = static_cast<PointerButton>(ProfileInteger(json, "pointerButton", Index(PointerButton::Count) - 1));
            binding.gamepadButton = static_cast<GamepadButton>(ProfileInteger(json, "gamepadButton", Index(GamepadButton::Count) - 1));
            binding.gamepadAxis = static_cast<GamepadAxis>(ProfileInteger(json, "gamepadAxis", Index(GamepadAxis::Count) - 1));
            binding.rawControl = static_cast<std::uint16_t>(ProfileInteger(json, "rawControl", 255));
            binding.scale = ProfileFloat(json, "scale", 1.0F, std::numeric_limits<float>::lowest(), std::numeric_limits<float>::max());
            binding.component = static_cast<std::uint8_t>(ProfileInteger(json, "component", 1));
            binding.deadzoneKind =
                static_cast<DeadzoneKind>(ProfileInteger(json, "deadzoneKind", Index(DeadzoneKind::UnipolarFromPositiveOne)));
            binding.deadzone = ProfileFloat(json, "deadzone", 0.0F, 0.0, 1.0);
            binding.digitalThreshold = ProfileFloat(json, "digitalThreshold", 0.5F, 0.0, 1.0);
            if (const auto chord = json.find("chord"); chord != json.end()) {
                if (!chord->is_array() || chord->size() > binding.chord.size())
                    throw std::invalid_argument("Input binding chord exceeds its supported shape.");
                binding.chordSize = static_cast<std::uint8_t>(chord->size());
                for (std::size_t i = 0; i < binding.chordSize; ++i)
                    binding.chord[i] = static_cast<Key>(ProfileInteger((*chord)[i], Index(Key::Count) - 1));
            }
            if (ProfileInteger(json, "chordSize", binding.chord.size(), binding.chordSize) != binding.chordSize)
                throw std::invalid_argument("Input binding chord size disagrees with its keys.");
            if (const auto mods = json.find("modifiers"); mods != json.end()) {
                if (!mods->is_object())
                    throw std::invalid_argument("Input binding modifiers must be an object.");
                binding.requiredModifiers = {mods->value("control", false), mods->value("shift", false), mods->value("alt", false),
                                             mods->value("command", false)};
            }
            return binding;
        }
    }  // namespace

    /** @copydoc ParseBindingProfile */
    Result<InputBindingProfile> ParseBindingProfile(const std::string_view value) {
        if (constexpr std::size_t maximumProfileBytes = 1024U * 1024U; value.empty() || value.size() > maximumProfileBytes)
            return Result<InputBindingProfile>::Failure(
                MakeError(Errors::ProfileMalformed, "Input profile size is outside the supported bounds."));
        try {
            bool duplicateKey = false;
            std::vector<std::unordered_set<std::string>> keysByDepth;
            const nlohmann::json::parser_callback_t callback = [&duplicateKey, &keysByDepth](const int depth,
                                                                                             const nlohmann::json::parse_event_t event,
                                                                                             nlohmann::json &parsed)  // NOSONAR
            {
                if (depth > 32)
                    throw std::invalid_argument("Input profile nesting exceeds its supported limit.");
                if (event == nlohmann::json::parse_event_t::object_start) {
                    if (keysByDepth.size() <= static_cast<std::size_t>(depth))
                        keysByDepth.resize(static_cast<std::size_t>(depth) + 1);
                    keysByDepth[static_cast<std::size_t>(depth)].clear();
                } else if (event == nlohmann::json::parse_event_t::key) {
                    const std::size_t objectDepth = depth > 0 ? static_cast<std::size_t>(depth - 1) : 0;
                    if (keysByDepth.size() <= objectDepth)
                        keysByDepth.resize(objectDepth + 1);
                    duplicateKey = !keysByDepth[objectDepth].insert(parsed.get<std::string>()).second || duplicateKey;
                }
                return !duplicateKey;
            };
            const nlohmann::json json = nlohmann::json::parse(value, callback, true, false);
            if (duplicateKey || !json.is_object())
                return Result<InputBindingProfile>::Failure(
                    MakeError(Errors::ProfileMalformed, "Input profile contains duplicate keys or is not an object."));
            InputBindingProfile profile;
            const auto &wireSchema = json.at("schemaVersion");
            if (!wireSchema.is_number_integer() || (wireSchema != 1 && wireSchema != CurrentInputBindingProfileSchema))
                return Result<InputBindingProfile>::Failure(MakeError(Errors::ProfileInvalidSchema, "Invalid input profile schema."));
            const auto sourceSchema = wireSchema.get<std::uint32_t>();
            profile.profileId = json.at("profileId").get<std::string>();
            if (Result<std::vector<BindingOverride>> overrides = ParseOverrides(json, sourceSchema); overrides.HasError())
                return Result<InputBindingProfile>::Failure(overrides.ErrorValue());
            else
                profile.overrides = std::move(overrides).Value();
            if (profile.profileId.empty() || profile.profileId.size() > 256)
                return Result<InputBindingProfile>::Failure(MakeError(Errors::ProfileInvalidSchema, "Invalid input profile schema."));
            if (const auto valid = ValidateStoredProfile(profile); valid.HasError())
                return Result<InputBindingProfile>::Failure(valid.ErrorValue());
            return Result<InputBindingProfile>::Success(std::move(profile));
        } catch (const nlohmann::json::exception &exception) {
            return Result<InputBindingProfile>::Failure(MakeError(Errors::ProfileMalformed, exception.what()));
        } catch (const std::invalid_argument &exception) {
            return Result<InputBindingProfile>::Failure(MakeError(Errors::ProfileMalformed, exception.what()));
        }
    }

    /** @copydoc SerializeBindingProfile */
    Result<std::string> SerializeBindingProfile(const InputBindingProfile &profile) {
        if (profile.schemaVersion != CurrentInputBindingProfileSchema || profile.profileId.empty())
            return Result<std::string>::Failure(MakeError(Errors::ProfileInvalidSchema, "Invalid input profile schema."));
        if (const auto valid = ValidateStoredProfile(profile); valid.HasError())
            return Result<std::string>::Failure(valid.ErrorValue());
        nlohmann::json json{{"schemaVersion", profile.schemaVersion},
                            {"profileId", profile.profileId},
                            {"overrides", nlohmann::json::array()}};
        for (const BindingOverride &overrideValue : profile.overrides) {
            nlohmann::json entry{{"action", overrideValue.action.Value()}, {"bindings", nlohmann::json::array()}};
            for (const InputBinding &binding : overrideValue.bindings) {
                if (!binding.accessibility.IsValid())
                    return Result<std::string>::Failure(
                        MakeError(Errors::ProfileValidationFailed, "Input accessibility policy is invalid."));
                if (!binding.gyroscope.IsValid() ||
                    (binding.kind != BindingControlKind::GyroscopeAxis && binding.gyroscope != GyroscopeBindingPolicy{}))
                    return Result<std::string>::Failure(
                        MakeError(Errors::ProfileValidationFailed, "Input gyroscope calibration is invalid for this binding."));
                nlohmann::json bindingJson;
                to_json(bindingJson, binding);
                entry["bindings"].push_back(std::move(bindingJson));
            }
            json["overrides"].push_back(std::move(entry));
        }
        std::string serialized = json.dump(2) + "\n";
        if (serialized.size() > 1024U * 1024U)
            return Result<std::string>::Failure(MakeError(Errors::ProfileMalformed, "Input profile exceeds its storage size limit."));
        return Result<std::string>::Success(std::move(serialized));
    }

    Result<InputBindingProfile> LoadBindingProfile(const std::filesystem::path &path) {
        std::error_code error;
        const std::uintmax_t size = std::filesystem::file_size(path, error);
        if (error || size == 0 || size > 1024U * 1024U)
            return Result<InputBindingProfile>::Failure(
                MakeError(Errors::ProfileReadFailed, "Input profile is missing or exceeds the size limit."));
        std::ifstream input(path, std::ios::binary);
        if (!input)
            return Result<InputBindingProfile>::Failure(MakeError(Errors::ProfileReadFailed, "Unable to read input profile."));
        std::string bytes(static_cast<std::size_t>(size) + 1, '\0');
        input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (input.bad() || input.gcount() > static_cast<std::streamsize>(size))
            return Result<InputBindingProfile>::Failure(MakeError(Errors::ProfileReadFailed, "Input profile changed during reading."));
        bytes.resize(static_cast<std::size_t>(input.gcount()));
        return ParseBindingProfile(bytes);
    }

    /** @copydoc LoadBindingProfileLayers */
    Result<InputBindingProfile> LoadBindingProfileLayers(const std::span<const std::filesystem::path> paths) {
        InputBindingProfile merged{.profileId = "composed"};
        for (const auto &path : paths) {
            if (path.empty())
                continue;
            std::error_code error;
            const bool exists = std::filesystem::exists(path, error);
            if (error)
                return Result<InputBindingProfile>::Failure(MakeError(Errors::ProfileReadFailed, error.message()));
            if (!exists)
                continue;
            auto loaded = LoadBindingProfile(path);
            if (loaded.HasError())
                return Result<InputBindingProfile>::Failure(loaded.ErrorValue());
            auto layered = MergeBindingProfiles(merged, loaded.Value());
            if (layered.HasError())
                return Result<InputBindingProfile>::Failure(layered.ErrorValue());
            merged = std::move(layered).Value();
        }
        return Result<InputBindingProfile>::Success(std::move(merged));
    }

    namespace {
        /** @brief Exclusively creates and flushes an owned same-directory staging file before publication. */
        Result<void> WriteProfileTemporary(const std::filesystem::path &path, const std::string &bytes, bool &created) {
#if defined(_WIN32)
            const HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle == INVALID_HANDLE_VALUE)
                return Result<void>::Failure(
                    MakeError(Errors::ProfileWriteFailed, "Unable to create a private input profile staging file."));
            created = true;
            DWORD written = 0;
            const bool flushed = WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
                                 written == bytes.size() && FlushFileBuffers(handle);
            const bool closed = CloseHandle(handle) != 0;
#else
            const int handle = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
            if (handle < 0)
                return Result<void>::Failure(
                    MakeError(Errors::ProfileWriteFailed, "Unable to create a private input profile staging file."));
            created = true;
            std::size_t written = 0;
            while (written < bytes.size()) {
                const auto count = write(handle, bytes.data() + written, bytes.size() - written);
                if (count <= 0)
                    break;
                written += static_cast<std::size_t>(count);
            }
            const bool flushed = written == bytes.size() && fsync(handle) == 0;
            const bool closed = close(handle) == 0;
#endif
            if (!flushed || !closed)
                return Result<void>::Failure(
                    MakeError(Errors::ProfileWriteFailed, "Unable to flush the complete input profile staging file."));
            return Result<void>::Success();
        }
    }  // namespace

    Result<void> SaveBindingProfileAtomically(const std::filesystem::path &path, const InputBindingProfile &profile) {
        if (path.empty())
            return Result<void>::Failure(MakeError(Errors::ProfileWriteFailed, "Input profile path is empty."));
        const Result<std::string> serialized = SerializeBindingProfile(profile);
        if (serialized.HasError())
            return Result<void>::Failure(serialized.ErrorValue());
        std::error_code error;
        if (!path.parent_path().empty())
            std::filesystem::create_directories(path.parent_path(), error);
        if (error)
            return Result<void>::Failure(MakeError(Errors::ProfileDirectoryCreationFailed, error.message()));
        std::filesystem::path temporary = path;
        temporary += std::filesystem::path{".tmp."};
        temporary += std::filesystem::path{std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())};
        bool created = false;
        if (const auto written = WriteProfileTemporary(temporary, serialized.Value(), created); written.HasError()) {
            if (created)
                std::filesystem::remove(temporary, error);
            return written;
        }
#if defined(_WIN32)
        if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            const DWORD nativeError = GetLastError();
            std::filesystem::remove(temporary, error);
            return Result<void>::Failure(MakeError(Errors::ProfilePromotionFailed, "Atomic profile replacement failed with Win32 error " +
                                                                                       std::to_string(nativeError) + '.'));
        }
#else
        std::filesystem::rename(temporary, path, error);  // NOSONAR(cpp:S2083)
        if (error) {
            const std::string message = error.message();
            std::filesystem::remove(temporary, error);  // NOSONAR(cpp:S2083)
            return Result<void>::Failure(MakeError(Errors::ProfilePromotionFailed, message));
        }
        const auto parent = path.parent_path().empty() ? std::filesystem::path{"."} : path.parent_path();
        const int directory = open(parent.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (directory < 0)
            return Result<void>::Failure(
                MakeError(Errors::ProfilePromotionFailed,
                          "Input profile was replaced, but its directory could not be opened for synchronization."));
        const bool synced = fsync(directory) == 0;
        const bool closed = close(directory) == 0;
        if (!synced || !closed)
            return Result<void>::Failure(
                MakeError(Errors::ProfilePromotionFailed, "Input profile was replaced, but directory durability could not be confirmed."));
#endif
        return Result<void>::Success();
    }

    namespace {
        int Priority(const InputContextKind kind) noexcept {
            return static_cast<int>(kind);
        }

        bool ModifiersMatch(const ModifierState &actual, const ModifierState &required) noexcept {
            return actual == required;
        }
    }  // namespace

    namespace {
        /** @brief Rejects redirects escaping one host-admitted root before profile read or publication. */
        Result<std::filesystem::path> ContainedProfilePath(const std::filesystem::path &root, const std::filesystem::path &relativePath) {
            if (!root.is_absolute())
                return Result<std::filesystem::path>::Failure(
                    MakeError(Errors::ProfileWriteFailed, "Input profile root must be absolute."));
            std::error_code error;
            const auto anchor = std::filesystem::weakly_canonical(root, error);
            if (error)
                return Result<std::filesystem::path>::Failure(MakeError(Errors::ProfileWriteFailed, error.message()));
            const auto path = anchor / relativePath;
            const auto resolved = std::filesystem::weakly_canonical(path, error);
            const auto relative = resolved.lexically_relative(anchor);
            if (error || relative.empty() || *relative.begin() == ".." || relative.is_absolute())
                return Result<std::filesystem::path>::Failure(
                    MakeError(Errors::ProfileWriteFailed, "Input profile escapes its admitted root."));
            return Result<std::filesystem::path>::Success(path);
        }
    }  // namespace

    /** @copydoc ResolveProjectBindingProfilePath */
    Result<std::filesystem::path> ResolveProjectBindingProfilePath(const std::filesystem::path &userHome,
                                                                   const std::string_view projectId) {
        if (!userHome.is_absolute() || projectId.empty() || projectId.size() > 240 || !IsValidUtf8ScalarSequence(projectId) ||
            projectId == "." || projectId == ".." || projectId.back() == '.' || projectId.back() == ' ' ||
            std::ranges::any_of(projectId, [](const unsigned char byte) {
            return byte < 32 || byte == 127 || std::string_view{"<>:\"/\\|?*"}.find(static_cast<char>(byte)) != std::string_view::npos;
        }))
            return Result<std::filesystem::path>::Failure(
                MakeError(Errors::ProfileWriteFailed, "Project input profile identity is not a portable filename."));
        std::string stem{projectId.substr(0, projectId.find('.'))};
        std::ranges::transform(stem, stem.begin(), [](const unsigned char byte) {
            return byte >= 'a' && byte <= 'z' ? static_cast<char>(byte - 'a' + 'A') : static_cast<char>(byte);
        });
        if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" ||
            (stem.size() == 4 && (stem.starts_with("COM") || stem.starts_with("LPT")) && stem.back() >= '1' && stem.back() <= '9'))
            return Result<std::filesystem::path>::Failure(
                MakeError(Errors::ProfileWriteFailed, "Project input profile identity is a reserved filename."));
        return ContainedProfilePath(userHome, std::filesystem::path{".horo"} / "input" / "projects" /
                                                  std::filesystem::u8path(std::string{projectId} + ".json"));
    }

    /** @copydoc ResolveBindingProfilePaths */
    Result<BindingProfilePaths> ResolveBindingProfilePaths(const std::filesystem::path &projectRoot, const std::filesystem::path &userHome,
                                                           const std::string_view projectId) {
        auto editor = ContainedProfilePath(userHome, std::filesystem::path{".horo"} / "input" / "editor.json");
        if (editor.HasError())
            return Result<BindingProfilePaths>::Failure(editor.ErrorValue());
        BindingProfilePaths paths{.editorUser = std::move(editor).Value()};
        if (!projectRoot.empty()) {
            auto project = ContainedProfilePath(projectRoot, std::filesystem::path{".horo"} / "input.json");
            if (project.HasError())
                return Result<BindingProfilePaths>::Failure(project.ErrorValue());
            paths.projectDefaults = std::move(project).Value();
        }
        if (!projectId.empty()) {
            auto user = ResolveProjectBindingProfilePath(userHome, projectId);
            if (user.HasError())
                return Result<BindingProfilePaths>::Failure(user.ErrorValue());
            paths.projectUser = std::move(user).Value();
        }
        return Result<BindingProfilePaths>::Success(std::move(paths));
    }

    namespace {
        /** @brief Projects authored layers onto the existing active action registry without changing stored data. */
        void RetainRegisteredOverrides(InputBindingProfile &profile, const std::span<const ActionDescriptor> actions) {
            std::erase_if(profile.overrides, [actions](const BindingOverride &entry) {
                return std::ranges::find(actions, entry.action, &ActionDescriptor::id) == actions.end();
            });
        }

        /** @brief Loads the candidate projected onto the active action registry in reload order. */
        Result<InputBindingProfile> LoadRegisteredProfile(const BindingProfilePaths &paths, std::span<const ActionDescriptor> actions) {
            const std::array ordered{paths.projectDefaults, paths.editorUser, paths.projectUser};
            auto loaded = LoadBindingProfileLayers(ordered);
            if (loaded.HasError())
                return loaded;
            auto candidate = std::move(loaded).Value();
            RetainRegisteredOverrides(candidate, actions);
            return Result<InputBindingProfile>::Success(std::move(candidate));
        }
    }  // namespace

    /** @copydoc CommitBindingProfileChange */
    Result<void> CommitBindingProfileChange(InputRouter &router, const BindingProfilePaths &paths, const BindingProfileScope scope,
                                            BindingOverride change) {
        if (scope != BindingProfileScope::EditorUser && scope != BindingProfileScope::ProjectUser)
            return Result<void>::Failure(MakeError(Errors::ProfileWriteFailed, "Input binding scope is unsupported."));
        const auto actions = router.Actions();
        if (std::ranges::find(actions, change.action, &ActionDescriptor::id) == actions.end())
            return Result<void>::Failure(
                MakeError(Errors::ProfileValidationFailed, "The binding change references an unregistered action."));
        const std::array orderedPaths{paths.projectDefaults, paths.editorUser, paths.projectUser};
        const std::size_t selected = scope == BindingProfileScope::EditorUser ? 1 : 2;
        if (orderedPaths[selected].empty())
            return Result<void>::Failure(MakeError(Errors::ProfileWriteFailed, "The requested input profile scope is unavailable."));
        std::array<InputBindingProfile, 3> layers;
        for (std::size_t index = 0; index < orderedPaths.size(); ++index) {
            auto loaded = LoadBindingProfileLayers(std::span(orderedPaths).subspan(index, 1));
            if (loaded.HasError())
                return Result<void>::Failure(loaded.ErrorValue());
            layers[index] = std::move(loaded).Value();
        }
        auto &target = layers[selected];
        target.profileId = scope == BindingProfileScope::EditorUser ? "editor-global" : "project-user";
        const auto existing = std::ranges::find(target.overrides, change.action, &BindingOverride::action);
        if (existing == target.overrides.end())
            target.overrides.push_back(std::move(change));
        else
            *existing = std::move(change);
        InputBindingProfile merged;
        for (const auto &layer : layers) {
            auto next = MergeBindingProfiles(merged, layer);
            if (next.HasError())
                return Result<void>::Failure(next.ErrorValue());
            merged = std::move(next).Value();
        }
        RetainRegisteredOverrides(merged, actions);
        if (const auto validation = ValidateBindingProfile(router.Actions(), merged); !validation.IsValid())
            return Result<void>::Failure(MakeError(Errors::ProfileValidationFailed, validation.diagnostics.front().message));
        if (auto saved = SaveBindingProfileAtomically(orderedPaths[selected], target); saved.HasError())
            return saved;
        return router.SetProfile(std::move(merged));
    }

    /** @copydoc Detail::PeekAccessibilityPhysical */
    ButtonState Detail::PeekAccessibilityPhysical(const InputBinding &binding, const RawInputSnapshot &raw,
                                                  const RawInputSnapshot *previous, const std::optional<GamepadDeviceId> device) noexcept {
        switch (binding.kind) {
            case BindingControlKind::Key:
                return raw.State(binding.key);
            case BindingControlKind::PointerButton:
                return raw.State(binding.pointerButton);
            case BindingControlKind::PointerWheelX:
                return {raw.pointer.wheelX != 0, raw.pointer.wheelX != 0, false};
            case BindingControlKind::PointerWheelY:
                return {raw.pointer.wheelY != 0, raw.pointer.wheelY != 0, false};
            default:
                if (device)
                    if (const auto *pad = raw.FindGamepad(*device))
                        return EvaluateBindingOnPad(binding, *pad, previous).state;
                return {};
        }
    }

    /** @copydoc InputRouter::Impl::ContextEligible */
    bool InputRouter::Impl::ContextEligible(const std::uint64_t token, const bool requireRouting) const noexcept {
        if ((requireRouting && !collection->routingAllowed) || (snapshot && !snapshot->window.focused))
            return false;
        const auto found = std::ranges::find(contexts, token, &Context::token);
        if (found == contexts.end() || (modalBarrier && Priority(found->kind) < Priority(InputContextKind::ModalRoot)))
            return false;
        return std::ranges::none_of(contexts, [&](const Context &candidate) {
            if (found->kind == InputContextKind::Gameplay && candidate.kind == InputContextKind::FocusedGuiWidget &&
                candidate.propagation == InputContextPropagation::GameplayPassThrough)
                return false;
            return Priority(candidate.kind) > Priority(found->kind) || (candidate.kind == found->kind && candidate.token > found->token);
        });
    }

    /** @copydoc InputRouter::Impl::CancelIneligibleAccessibility */
    void InputRouter::Impl::CancelIneligibleAccessibility() noexcept {
        for (auto &context : contexts) {
            if (!ContextEligible(context.token, false)) {
                AdvanceRevision(context.bindingContinuity);
                accessibility.CancelContext(context.token);
                context.sticky.Reset();
            }
        }
    }

    /** @copydoc InputRouter::Impl::ObserveCaptureContinuity */
    void InputRouter::Impl::ObserveCaptureContinuity(const bool focusLost, const bool resetModifiers) noexcept {
        const bool padsChanged = previousSnapshot && !SameGamepadLayout(*snapshot, previousSnapshot->gamepads);
        const bool hadPointer = previousSnapshot && previousSnapshot->window.pointerDeviceAvailable;
        const bool pointerLost = snapshot->pointer.deviceLostThisFrame || (hadPointer && !snapshot->window.pointerDeviceAvailable);
        const bool interrupted = focusLost || padsChanged || pointerLost || snapshot->State(Key::Escape).pressed;
        const bool clearModifiers = focusLost || padsChanged || resetModifiers;
        if (!interrupted && !clearModifiers)
            return;
        for (auto &context : contexts) {
            if (interrupted)
                AdvanceRevision(context.bindingContinuity);
            if (clearModifiers)
                context.sticky.Reset();
        }
    }

    InputRouter::InputRouter() : impl_(std::make_unique<Impl>()) {
        impl_->collection = std::make_shared<InputCollectionLifetime>(*this);
    }

    InputRouter::~InputRouter() {
        impl_->collection->router = nullptr;
        if (impl_->capture)
            impl_->capture->owner->capturingRouter_ = nullptr;
    }

    IInputCaptureOwner::~IInputCaptureOwner() {
        if (capturingRouter_)
            capturingRouter_->OnCaptureOwnerDestroyed(this);
    }

    void InputRouter::BeginFrame(const RawInputSnapshot &snapshot) {
        // Legacy empty-source publication cannot fail: it does not register or append candidates.
        impl_->collection->CommitEmpty();
        CommitRawFrame(snapshot);
    }

    void InputRouter::CommitRawFrame(const RawInputSnapshot &snapshot) {
        impl_->bindingCaptureTerminal = false;
        impl_->modalBarrier =
            std::exchange(impl_->blockNextFrame, false) || std::ranges::any_of(impl_->contexts, [](const Impl::Context &context) {
            return Priority(context.kind) >= Priority(InputContextKind::ModalRoot);
        });
        impl_->previousSnapshot = impl_->snapshot;
        impl_->snapshot = &snapshot;
        impl_->previousPlayerDevices.fill(std::nullopt);
        if (impl_->previousSnapshot)
            for (const auto &pad : impl_->previousSnapshot->gamepads)
                if (const auto player = impl_->assignments.PlayerFor(pad.id))
                    impl_->previousPlayerDevices[*player] = pad.id;
        impl_->textFocus.served = false;
        impl_->textFocus.blockedFrame = false;
        const bool focusLost = !snapshot.window.focused || snapshot.focusLostThisFrame;
        if (focusLost) {
            impl_->textFocus.focusToken = 0;
            impl_->textFocus.minimumCompositionRevision = snapshot.compositionRevision + 1;
            impl_->textFocus.blockedFrame = true;
        }
        impl_->consumed.keys.reset();
        impl_->consumed.pointerButtons.reset();
        impl_->consumed.gyroTransitions.reset();
        impl_->consumed.touchContacts.reset();
        impl_->consumed.pointerMotion = false;
        impl_->consumed.gamepadTransitions.clear();
        impl_->consumed.wheelX = false;
        impl_->consumed.wheelY = false;
        impl_->assignments.RetainConnected(snapshot.gamepads);
        const bool resetModifiers =
            impl_->accessibility.BeginFrame(snapshot, impl_->previousSnapshot, impl_->assignments, impl_->keyboardMousePlayer);
        impl_->ObserveCaptureContinuity(focusLost, resetModifiers);
        // Final context eligibility cannot detect a focus loss followed by recovery in this sample.
        if (focusLost)
            impl_->accessibility.CancelAll();
        else
            impl_->CancelIneligibleAccessibility();
        for (auto &context : impl_->contexts)
            if (impl_->ContextEligible(context.token, false))
                context.sticky.Observe(snapshot.modifiers);
        if (impl_->capture && focusLost)
            CancelCapture(CaptureCancellationReason::FocusLost);
        else if (impl_->capture && !snapshot.HasContinuousPointerDevice())
            CancelCapture(CaptureCancellationReason::DeviceDisconnected);
        else if (impl_->capture && snapshot.State(Key::Escape).pressed)
            CancelCapture(CaptureCancellationReason::Escape);
    }

    void InputRouter::EndFrame() noexcept {
        if (impl_->capture && impl_->snapshot && impl_->snapshot->State(impl_->capture->button).released)
            CancelCapture(CaptureCancellationReason::Released);
        impl_->accessibility.EndFrame();
    }

    /** @copydoc InputRouter::FinishBindingCapture */
    void InputRouter::FinishBindingCapture() noexcept {
        impl_->bindingCaptureTerminal = true;
        impl_->modalBarrier = true;
        impl_->blockNextFrame = true;
    }

    /** @copydoc InputRouter::PushContext(InputContextId, InputContextKind) */
    InputContextToken InputRouter::PushContext(InputContextId id, const InputContextKind kind) {
        return PushContext(std::move(id), kind, InputContextPropagation::Exclusive);
    }

    /** @copydoc InputRouter::PushContext(InputContextId, InputContextKind, InputContextPropagation) */
    InputContextToken InputRouter::PushContext(InputContextId id, const InputContextKind kind, const InputContextPropagation propagation) {
        using enum InputContextKind;
        if (static_cast<std::uint8_t>(kind) > static_cast<std::uint8_t>(NativeDialog) ||
            (propagation != InputContextPropagation::Exclusive && propagation != InputContextPropagation::GameplayPassThrough) ||
            (propagation == InputContextPropagation::GameplayPassThrough && kind != FocusedGuiWidget))
            return {};
        if (impl_->nextToken == 0)
            return {};
        const std::uint64_t token = impl_->nextToken;
        AdvanceRevision(impl_->nextToken);
        if (impl_->textFocus.focusToken != 0) {
            const auto focused = std::ranges::find(impl_->contexts, impl_->textFocus.focusToken, &Impl::Context::token);
            if (focused != impl_->contexts.end() && Priority(kind) >= Priority(focused->kind)) {
                impl_->textFocus.focusToken = 0;
                impl_->textFocus.blockedFrame = true;
                impl_->textFocus.minimumCompositionRevision = Snapshot().compositionRevision + 1;
            }
        }
        if (kind == ModalRoot || kind == ModalChild || kind == NativeDialog) {
            CancelCapture(CaptureCancellationReason::ModalOpened);
            impl_->modalBarrier = true;
            impl_->textFocus.focusToken = 0;
            impl_->textFocus.blockedFrame = true;
            impl_->textFocus.minimumCompositionRevision = Snapshot().compositionRevision + 1;
            if (kind == NativeDialog)
                impl_->blockNextFrame = true;
        } else if (impl_->capture) {
            const auto capturedContext = std::ranges::find(impl_->contexts, impl_->capture->context, &Impl::Context::token);
            const bool retainsGameplayCapture = capturedContext != impl_->contexts.end() && capturedContext->kind == Gameplay &&
                                                propagation == InputContextPropagation::GameplayPassThrough;
            if (!retainsGameplayCapture && capturedContext != impl_->contexts.end() && Priority(kind) >= Priority(capturedContext->kind))
                CancelCapture(CaptureCancellationReason::ContextPreempted);
        }
        impl_->contexts.emplace_back(token, std::move(id), kind, propagation);
        impl_->CancelIneligibleAccessibility();
        if (impl_->ContextEligible(token, false))
            impl_->contexts.back().sticky.Observe(Snapshot().modifiers);
        return InputContextToken(this, token);
    }

    /** @copydoc InputRouter::FocusText */
    bool InputRouter::FocusText(const InputContextToken &context) noexcept {
        if (!IsContextActive(context))
            return false;
        if (const auto found = std::ranges::find(impl_->contexts, context.token_, &Impl::Context::token);
            found == impl_->contexts.end() || Priority(found->kind) < Priority(InputContextKind::FocusedGuiWidget))
            return false;
        if (impl_->textFocus.focusToken != context.token_) {
            impl_->textFocus.focusToken = context.token_;
            impl_->textFocus.blockedFrame = true;
            impl_->textFocus.minimumCompositionRevision = Snapshot().compositionRevision + 1;
        }
        return true;
    }

    /** @copydoc InputRouter::BlurText */
    void InputRouter::BlurText(const InputContextToken &context) noexcept {
        if (context.router_ != this || context.token_ != impl_->textFocus.focusToken)
            return;
        impl_->textFocus.focusToken = 0;
        impl_->textFocus.blockedFrame = true;
        impl_->textFocus.minimumCompositionRevision = Snapshot().compositionRevision + 1;
    }

    /** @copydoc InputRouter::TakeText */
    std::optional<TextInputDelivery> InputRouter::TakeText(const InputContextToken &context) {
        if (impl_->textFocus.served || impl_->textFocus.blockedFrame || context.token_ != impl_->textFocus.focusToken ||
            !IsContextActive(context))
            return std::nullopt;
        const RawInputSnapshot &snapshot = Snapshot();
        const bool compositionCurrent = snapshot.compositionRevision >= impl_->textFocus.minimumCompositionRevision;
        const bool compositionChanged =
            compositionCurrent && snapshot.compositionRevision != impl_->textFocus.lastDeliveredCompositionRevision;
        if (snapshot.text.empty() && !compositionChanged && !(compositionCurrent && snapshot.composition.active))
            return std::nullopt;
        TextInputDelivery delivery{.committed = snapshot.text,
                                   .composition = compositionCurrent ? snapshot.composition : TextCompositionState{},
                                   .compositionChanged = compositionChanged};
        impl_->textFocus.served = true;
        if (compositionCurrent)
            impl_->textFocus.lastDeliveredCompositionRevision = snapshot.compositionRevision;
        return delivery;
    }

    Result<PointerCaptureToken> InputRouter::CapturePointer(const InputContextToken &context, const PointerButton button,
                                                            IInputCaptureOwner &owner) {
        if (!IsContextActive(context))
            return Result<PointerCaptureToken>::Failure(MakeError(Errors::CaptureInactiveContext, "Input context is not active."));
        if (impl_->capture || owner.capturingRouter_)
            return Result<PointerCaptureToken>::Failure(MakeError(Errors::CaptureBusy, "Pointer is already captured."));
        if (impl_->snapshot && (!impl_->snapshot->window.focused || !impl_->snapshot->window.pointerDeviceAvailable))
            return Result<PointerCaptureToken>::Failure(MakeError(Errors::CaptureInactiveContext, "Pointer device is unavailable."));
        if (impl_->nextToken == 0)
            return Result<PointerCaptureToken>::Failure(MakeError(Errors::RoutingIdentityExhausted));
        const std::uint64_t token = impl_->nextToken;
        AdvanceRevision(impl_->nextToken);
        impl_->capture = Impl::Capture{token, context.token_, button, &owner};
        owner.capturingRouter_ = this;
        return Result<PointerCaptureToken>::Success(PointerCaptureToken(this, token));
    }

    void InputRouter::CancelCapture(const CaptureCancellationReason reason) noexcept {
        if (!impl_->capture)
            return;
        IInputCaptureOwner *owner = impl_->capture->owner;
        impl_->capture.reset();
        owner->capturingRouter_ = nullptr;
        owner->OnInputCaptureCancelled(reason);
    }

    bool InputRouter::HasCapture() const noexcept {
        return impl_->capture.has_value();
    }

    bool InputRouter::HasHigherPriorityContext(const InputContextKind kind) const noexcept {
        return (impl_->modalBarrier && Priority(kind) < Priority(InputContextKind::ModalRoot)) ||
               std::ranges::any_of(impl_->contexts, [kind](const Impl::Context &context) {
            return Priority(context.kind) > Priority(kind);
        });
    }

    bool InputRouter::IsContextActive(const InputContextToken &context) const noexcept {
        if (impl_->bindingCaptureTerminal)
            return false;
        return context.router_ == this && impl_->ContextEligible(context.token_);
    }

    const RawInputSnapshot &InputRouter::Snapshot() const noexcept {
        return impl_->snapshot ? *impl_->snapshot : impl_->empty;
    }

    Result<void> InputRouter::SetActionMap(std::vector<ActionDescriptor> actions, InputBindingProfile profile) {
        if (const BindingValidationReport validation = ValidateBindingProfile(actions, profile); !validation.IsValid())
            return Result<void>::Failure(MakeError(Errors::ActionMapValidationFailed, validation.diagnostics.front().message));
        auto identities = Detail::PrepareAccessibilityIdentities(actions, profile);
        if (identities.HasError())
            return Result<void>::Failure(identities.ErrorValue());
        impl_->accessibility.CancelAll();
        for (auto &context : impl_->contexts)
            context.sticky.Reset();
        impl_->actions = std::move(actions);
        impl_->profile = std::move(profile);
        impl_->accessibilityActions = std::move(identities).Value();
        AdvanceRevision(impl_->configurationRevision);
        impl_->collection->Reconfigure();
        return Result<void>::Success();
    }

    std::span<const ActionDescriptor> InputRouter::Actions() const noexcept {
        return impl_->actions;
    }

    const InputBindingProfile &InputRouter::Profile() const noexcept {
        return impl_->profile;
    }

    Result<void> InputRouter::SetProfile(InputBindingProfile profile) {
        if (const BindingValidationReport validation = ValidateBindingProfile(impl_->actions, profile); !validation.IsValid())
            return Result<void>::Failure(MakeError(Errors::ProfileValidationFailed, validation.diagnostics.front().message));
        auto identities = Detail::PrepareAccessibilityIdentities(impl_->actions, profile);
        if (identities.HasError())
            return Result<void>::Failure(identities.ErrorValue());
        impl_->accessibility.CancelAll();
        for (auto &context : impl_->contexts)
            context.sticky.Reset();
        impl_->profile = std::move(profile);
        impl_->accessibilityActions = std::move(identities).Value();
        AdvanceRevision(impl_->configurationRevision);
        impl_->collection->Reconfigure();
        return Result<void>::Success();
    }

    /** @copydoc InputRouter::ReloadProfile */
    Result<void> InputRouter::ReloadProfile(const BindingProfilePaths &paths) {
        auto loaded = LoadRegisteredProfile(paths, Actions());
        if (loaded.HasError())
            return Result<void>::Failure(loaded.ErrorValue());
        return SetProfile(std::move(loaded).Value());
    }

    /** @copydoc InputRouter::ValidateSavedProfile */
    Result<BindingValidationReport> InputRouter::ValidateSavedProfile(const BindingProfilePaths &paths) const {
        const auto actions = Actions();
        const auto candidate = LoadRegisteredProfile(paths, actions);
        if (candidate.HasError())
            return Result<BindingValidationReport>::Failure(candidate.ErrorValue());
        return Result<BindingValidationReport>::Success(ValidateBindingProfile(actions, candidate.Value()));
    }

    namespace {
        /** @brief Consumes one bounded digital transition without allocating. */
        template <std::size_t Size> bool ConsumeControl(std::bitset<Size> &bits, const std::size_t index) noexcept {
            if (index >= Size || bits.test(index))
                return false;
            bits.set(index);
            return true;
        }

        /** @brief Preserves held state while admitting a digital edge once in the exact frame ledger. */
        template <std::size_t Size>
        BindingEvaluationResult EvaluateDigital(ButtonState state, std::bitset<Size> &consumed, const std::size_t index) noexcept {
            if (state.pressed && !ConsumeControl(consumed, index))
                state.pressed = false;
            return {state.down ? 1.0F : 0.0F, state};
        }

        /** @brief Admits one wheel projection without allocating or replaying a consumed transition. */
        BindingEvaluationResult EvaluateWheel(const float wheel, bool &consumed) noexcept {
            const float axis = consumed ? 0.0F : wheel;
            const bool active = axis != 0.0F;
            consumed = consumed || active;
            return {axis, {active, active, false}};
        }

        template <typename ImplType>
        [[nodiscard]] BindingEvaluationResult EvaluateControlBinding(const InputBinding &binding, const RawInputSnapshot &snapshot,
                                                                     const std::optional<PlayerId> player, ImplType &impl,
                                                                     const bool consume = true,
                                                                     const std::optional<GamepadDeviceId> preferred = std::nullopt) {
            using enum BindingControlKind;
            switch (binding.kind) {
                case Key:
                    if (consume)
                        return EvaluateDigital(snapshot.State(binding.key), impl.consumed.keys, Index(binding.key));
                    return {snapshot.State(binding.key).down ? 1.0F : 0.0F, snapshot.State(binding.key)};
                case PointerButton:
                    if (!consume)
                        return {snapshot.State(binding.pointerButton).down ? 1.0F : 0.0F, snapshot.State(binding.pointerButton)};
                    return EvaluateDigital(snapshot.State(binding.pointerButton), impl.consumed.pointerButtons,
                                           Index(binding.pointerButton));
                case PointerWheelX:
                    if (!consume)
                        return {snapshot.pointer.wheelX, {snapshot.pointer.wheelX != 0, snapshot.pointer.wheelX != 0, false}};
                    return EvaluateWheel(snapshot.pointer.wheelX, impl.consumed.wheelX);
                case PointerWheelY:
                    if (!consume)
                        return {snapshot.pointer.wheelY, {snapshot.pointer.wheelY != 0, snapshot.pointer.wheelY != 0, false}};
                    return EvaluateWheel(snapshot.pointer.wheelY, impl.consumed.wheelY);
                case GyroscopeAxis: {
                    if (binding.gyroscope.source == GyroscopeSource::Gamepad)
                        return EvaluateGamepadBinding(binding, snapshot, impl.previousSnapshot, impl.assignments,
                                                      impl.previousPlayerDevices, player, impl.consumed.gamepadTransitions, consume,
                                                      preferred);
                    const float axis =
                        ResolveAnalogAxis(Detail::ReadGyroscopeAxis(snapshot.sensors[Index(SensorKind::Gyroscope)], binding.gyroscope),
                                          binding);
                    const float previous =
                        impl.previousSnapshot
                            ? ResolveAnalogAxis(Detail::ReadGyroscopeAxis(impl.previousSnapshot->sensors[Index(SensorKind::Gyroscope)],
                                                                          binding.gyroscope),
                                                binding)
                            : 0.0F;
                    auto state = DigitalStateFromAxis(axis, previous, binding.digitalThreshold);
                    if (consume && state.pressed && !ConsumeControl(impl.consumed.gyroTransitions, Index(binding.gyroscope.axis)))
                        state.pressed = false;
                    return {axis, state};
                }
                default: {
                    return EvaluateGamepadBinding(binding, snapshot, impl.previousSnapshot, impl.assignments, impl.previousPlayerDevices,
                                                  player, impl.consumed.gamepadTransitions, consume, preferred);
                }
            }
        }

        [[nodiscard]] bool IsBindingChordActive(const InputBinding &binding, const RawInputSnapshot &snapshot) {
            for (std::size_t index = 0; index < binding.chordSize; ++index)
                if (!snapshot.State(binding.chord[index]).down)
                    return false;
            return true;
        }

        struct BindingAccumulationTarget {
            ActionValue &value;
            bool &radial2D;
            float &radialDeadzone;
            ActionEvidence &evidence;
            ActionValue pointerEdges{};
            // Keep finite float contributions wide until every source has joined, then saturate once.
            double x{};
            double y{};
        };

        /** @brief Selects canonical source evidence from admitted edges with a stable simultaneous-modality order. */
        void AccumulateSource(const InputBinding &binding, const BindingEvaluationResult &evaluated, ActionEvidence &evidence) noexcept {
            if (!evaluated.state.down && !evaluated.state.pressed)
                return;
            const auto source = CanonicalActionSource(binding, evaluated.device);
            const bool meaningful = evaluated.state.pressed && source.modality != InputModality::Unknown;
            if (!evidence.source || (meaningful && !evidence.meaningful) ||
                (meaningful == evidence.meaningful && source.modality < evidence.source->modality))
                evidence.source = source;
            evidence.meaningful = evidence.meaningful || meaningful;
        }

        /** @brief Finalizes post-deadzone evidence; noise cannot drive presentation switching. */
        void FinalizeAction(BindingAccumulationTarget &target) noexcept {
            auto &evidence = target.evidence;
            auto &value = target.value;
            value.x = static_cast<float>(std::clamp(target.x + value.x, -1.0, 1.0));
            value.y = static_cast<float>(std::clamp(target.y + value.y, -1.0, 1.0));
            if (target.radial2D)
                ApplyRadialDeadzone(value, target.radialDeadzone);
            if (value.x == 0.0F && value.y == 0.0F)
                evidence.meaningful = false;
            evidence.status = ActionReadStatus::Resolved;
        }

        template <typename ImplType>
        void AccumulateBinding(const InputBinding &binding, const ActionDescriptor &descriptor, const RawInputSnapshot &snapshot,
                               const std::optional<PlayerId> player, ImplType &impl, BindingAccumulationTarget &target,
                               const std::uint64_t context, const std::size_t actionIndex, const std::size_t bindingIndex,
                               const ModifierState sticky, Detail::InputAccessibilityRouter::Transaction *transaction) {
            const bool accessible = binding.accessibility.IsEnabled();
            const bool chordEligible = IsBindingChordActive(binding, snapshot);
            const bool ownsKeyboard = Detail::OwnsKeyboardMouse(player, impl.keyboardMousePlayer);
            const ModifierState modifiers =
                ownsKeyboard ? (binding.accessibility.stickyModifiers ? sticky : snapshot.modifiers) : ModifierState{};
            const bool eligible = chordEligible && ModifiersMatch(modifiers, binding.requiredModifiers);
            if (!accessible && !eligible)
                return;
            if (!ownsKeyboard && Detail::RequiresKeyboardMouse(binding))
                return;

            auto &edges = Detail::RequiresPointer(binding) ? target.pointerEdges : target.value;
            const Detail::AccessibilityMappingKey mappingKey{context, impl.accessibilityActions[actionIndex], bindingIndex, player};
            std::optional<GamepadDeviceId> preferred;
            if (accessible && transaction)
                preferred = transaction->PreferredDevice(mappingKey);
            auto evaluated = EvaluateControlBinding(binding, snapshot, player, impl, eligible, preferred);
            if (accessible && transaction) {
                bool deviceHadNeutral = false;
                if (evaluated.device && impl.previousSnapshot && impl.previousSnapshot->FindGamepad(*evaluated.device)) {
                    const auto previous = Detail::PeekAccessibilityPhysical(binding, *impl.previousSnapshot, nullptr, evaluated.device);
                    deviceHadNeutral = !previous.down && !previous.pressed;
                }
                const Detail::AccessibilityMappingSample sample{evaluated.device, evaluated.state, snapshot.sampleTime,
                                                                eligible,         chordEligible,   deviceHadNeutral};
                const auto interpreted = transaction->Process(mappingKey, binding, sample);
                evaluated.state = interpreted.button;
                evaluated.axis = interpreted.button.down ? 1.0F : 0.0F;
                edges.repeated = edges.repeated || interpreted.repeated;
            }
            const auto state = evaluated.state;
            const float resolvedAxis =
                descriptor.valueType == ActionValueType::Digital ? (state.down || state.pressed ? 1.0F : 0.0F) : evaluated.axis;
            const double axis = static_cast<double>(resolvedAxis) * binding.scale;
            AccumulateSource(binding, evaluated, target.evidence);
            target.radial2D =
                target.radial2D || (descriptor.valueType == ActionValueType::Axis2D && binding.deadzoneKind == DeadzoneKind::Radial);
            target.radialDeadzone = std::max(target.radialDeadzone, binding.deadzone);
            if (descriptor.valueType == ActionValueType::Axis2D) {
                if (binding.component == 0)
                    target.x += axis;
                else
                    target.y += axis;
            } else
                target.x += axis;
            target.value.down = target.value.down || state.down;
            edges.pressed = edges.pressed || state.pressed;
            target.value.released = target.value.released || state.released;
        }
    }  // namespace

    /** @copydoc InputRouter::ReadAction */
    ActionValue InputRouter::ReadAction(const InputContextToken &context, const ActionId &actionId, const std::optional<PlayerId> player) {
        return ReadActionEvidence(context, actionId, player).value;
    }

    /** @copydoc InputRouter::ReadActionEvidence */
    ActionEvidence InputRouter::ReadActionEvidence(const InputContextToken &context, const ActionId &actionId,
                                                   const std::optional<PlayerId> player) {
        return ResolveAction(context, actionId, player, nullptr);
    }

    /** @copydoc InputRouter::ResolveAction */
    ActionEvidence InputRouter::ResolveAction(const InputContextToken &context, const ActionId &actionId,
                                              const std::optional<PlayerId> player, ActivationEdges *edges) {
        if (edges)
            *edges = {};
        ActionEvidence evidence;
        impl_->lastActionStatus = ActionReadStatus::Unavailable;
        ActionValue &value = evidence.value;
        if (context.router_ != this || !TokenActive(context.token_))
            return evidence;
        if (const auto release = impl_->accessibility.TakeReleases(context.token_, actionId, player); release.released) {
            value.released = true;
            evidence.status = impl_->lastActionStatus = release.status;
            return evidence;
        }
        if (!IsContextActive(context))
            return evidence;
        const auto descriptor = std::ranges::find(impl_->actions, actionId, &ActionDescriptor::id);
        if (descriptor == impl_->actions.end())
            return evidence;
        if (const auto contextEntry = std::ranges::find(impl_->contexts, context.token_, &Impl::Context::token);
            contextEntry == impl_->contexts.end() || contextEntry->id != descriptor->context)
            return evidence;
        const std::vector<InputBinding> *bindings = &descriptor->defaultBindings;
        if (const auto overrideValue = std::ranges::find(impl_->profile.overrides, actionId, &BindingOverride::action);
            overrideValue != impl_->profile.overrides.end())
            bindings = &overrideValue->bindings;
        const RawInputSnapshot &snapshot = Snapshot();
        const bool requiresClock = std::ranges::any_of(*bindings, [](const auto &binding) {
            return binding.accessibility.digital.holdMicroseconds != 0 || binding.accessibility.digital.repeat;
        });
        if (requiresClock && !snapshot.sampleTime) {
            impl_->accessibility.CancelAction(context.token_, actionId, player);
            value.released = impl_->accessibility.TakeReleases(context.token_, actionId, player).released;
            evidence.status = impl_->lastActionStatus = ActionReadStatus::ClockUnavailable;
            return evidence;
        }
        const auto actionIndex = static_cast<std::size_t>(descriptor - impl_->actions.begin());
        std::optional<Detail::InputAccessibilityRouter::Transaction> transaction;
        if (impl_->accessibilityActions[actionIndex])
            transaction.emplace(impl_->accessibility);
        const auto contextEntry = std::ranges::find(impl_->contexts, context.token_, &Impl::Context::token);
        const auto sticky = (player ? contextEntry->sticky.assigned : contextEntry->sticky.aggregate).Effective();
        const auto keysBefore = impl_->consumed.keys;
        const auto pointerBefore = impl_->consumed.pointerButtons;
        const auto gyroBefore = impl_->consumed.gyroTransitions;
        const auto gamepadCountBefore = impl_->consumed.gamepadTransitions.count;
        const bool wheelXBefore = impl_->consumed.wheelX;
        const bool wheelYBefore = impl_->consumed.wheelY;
        impl_->consumed.gamepadTransitions.capacityExceeded = false;
        bool radial2D = false;
        float radialDeadzone = 0.0F;
        BindingAccumulationTarget target{value, radial2D, radialDeadzone, evidence};
        const bool routePointer = impl_->MayRoutePointer(context.token_);
        for (std::size_t index = 0; index < bindings->size(); ++index) {
            const auto &binding = (*bindings)[index];
            if (!routePointer && Detail::RequiresPointer(binding))
                continue;
            AccumulateBinding(binding, *descriptor, snapshot, player, *impl_, target, context.token_, actionIndex, index, sticky,
                              transaction ? &*transaction : nullptr);
        }
        if (impl_->consumed.gamepadTransitions.capacityExceeded || (transaction && transaction->CapacityFailed())) {
            impl_->consumed.keys = keysBefore;
            impl_->consumed.pointerButtons = pointerBefore;
            impl_->consumed.gyroTransitions = gyroBefore;
            impl_->consumed.gamepadTransitions.count = gamepadCountBefore;
            impl_->consumed.wheelX = wheelXBefore;
            impl_->consumed.wheelY = wheelYBefore;
            evidence = {};
            evidence.status = ActionReadStatus::CapacityExceeded;
            impl_->lastActionStatus = evidence.status;
            return evidence;
        }
        if (transaction) {
            transaction->Commit();
            if (transaction->ConsumesSticky())
                contextEntry->sticky.Consume();
        }
        if (edges) {
            edges->pressed = value.pressed;
            edges->repeated = value.repeated;
            edges->pointerPressed = target.pointerEdges.pressed;
            edges->pointerRepeated = target.pointerEdges.repeated;
        }
        impl_->collection->Accumulate(context.token_, actionIndex, player, value, edges);
        value.pressed = value.pressed || target.pointerEdges.pressed;
        value.repeated = value.repeated || target.pointerEdges.repeated;
        FinalizeAction(target);
        impl_->lastActionStatus = evidence.status;
        return evidence;
    }

    /** @copydoc InputRouter::LastActionStatus */
    ActionReadStatus InputRouter::LastActionStatus() const noexcept {
        return impl_->lastActionStatus;
    }

    /** @copydoc InputRouter::TryDequeueRetiredActionRelease */
    bool InputRouter::TryDequeueRetiredActionRelease(RetiredInputActionRelease &release) noexcept {
        return impl_->accessibility.TryDequeueRetired(release);
    }

    /** @copydoc InputRouter::RoutingState */
    InputRoutingState InputRouter::RoutingState(const InputContextToken &context) const noexcept {
        return {context.router_ == this && TokenActive(context.token_) ? context.token_ : 0,
                impl_->configurationRevision,
                impl_->assignmentRevision,
                impl_->contexts.size(),
                Snapshot().gamepads.size(),
                impl_->previousSnapshot ? impl_->previousSnapshot->gamepads.size() : 0};
    }

    /** @copydoc InputRouter::ContextMatches */
    bool InputRouter::ContextMatches(const InputContextToken &context, const InputContextId &id) const noexcept {
        if (context.router_ != this)
            return false;
        const auto found = std::ranges::find(impl_->contexts, context.token_, &Impl::Context::token);
        return found != impl_->contexts.end() && found->id == id;
    }

    bool InputRouter::ConsumeKey(const InputContextToken &context, const Key key) {
        if (!IsContextActive(context) || !Snapshot().State(key).pressed)
            return false;
        return ConsumeControl(impl_->consumed.keys, Index(key));
    }

    bool InputRouter::ConsumePointerButton(const InputContextToken &context, const PointerButton button) {
        if (!IsContextActive(context) || !impl_->MayRoutePointer(context.token_) || !Snapshot().State(button).pressed)
            return false;
        return ConsumeControl(impl_->consumed.pointerButtons, Index(button));
    }

    /** @copydoc InputRouter::ConsumeTouchContact */
    bool InputRouter::ConsumeTouchContact(const InputContextToken &context, const TouchContactId contact) {
        if (!contact.IsValid() || !IsContextActive(context))
            return false;
        const auto &touches = Snapshot().touches;
        const auto found = std::ranges::find(touches, contact, &TouchContactState::id);
        if (found == touches.end() || !found->contact.pressed || found->cancelled || Snapshot().touchOverflow)
            return false;
        return ConsumeControl(impl_->consumed.touchContacts, static_cast<std::size_t>(found - touches.begin()));
    }

    /** @copydoc InputRouter::ConsumePointerMotion */
    bool InputRouter::ConsumePointerMotion(const InputContextToken &context) {
        if (!IsContextActive(context) || !impl_->MayRoutePointer(context.token_) || impl_->consumed.pointerMotion)
            return false;
        impl_->consumed.pointerMotion = true;
        return true;
    }

    /** @copydoc InputRouter::Impl::RecordAssignmentChange */
    void InputRouter::Impl::RecordAssignmentChange(const std::optional<PlayerId> previous, const std::optional<PlayerId> next) noexcept {
        AdvanceRevision(assignmentRevision);
        if (previous)
            playerAssignmentRevisions[*previous] = assignmentRevision;
        if (next)
            playerAssignmentRevisions[*next] = assignmentRevision;
    }

    bool InputRouter::AssignGamepad(const PlayerId player, const GamepadDeviceId gamepad) {
        if (Snapshot().FindGamepad(gamepad) == nullptr)
            return false;
        const auto displaced = impl_->assignments.GamepadFor(player);
        if (displaced == gamepad)
            return true;
        const auto previous = impl_->assignments.PlayerFor(gamepad);
        if (!impl_->assignments.Assign(player, gamepad))
            return false;
        impl_->RecordAssignmentChange(previous, player);
        impl_->accessibility.CancelDevices(gamepad, displaced);
        for (auto &context : impl_->contexts)
            context.sticky.Reset();
        return true;
    }

    void InputRouter::UnassignGamepad(const GamepadDeviceId gamepad) noexcept {
        const auto previous = impl_->assignments.PlayerFor(gamepad);
        if (!previous)
            return;
        impl_->assignments.Unassign(gamepad);
        impl_->accessibility.CancelDevices(gamepad);
        for (auto &context : impl_->contexts)
            context.sticky.Reset();
        impl_->RecordAssignmentChange(previous, std::nullopt);
    }

    std::optional<PlayerId> InputRouter::PlayerForGamepad(const GamepadDeviceId gamepad) const noexcept {
        return impl_->assignments.PlayerFor(gamepad);
    }

    /** @copydoc InputRouter::AssignKeyboardMouse */
    void InputRouter::AssignKeyboardMouse(const std::optional<PlayerId> player) noexcept {
        if (impl_->keyboardMousePlayer != player) {
            impl_->RecordAssignmentChange(impl_->keyboardMousePlayer, player);
            impl_->keyboardMousePlayer = player;
            impl_->accessibility.CancelAssignedKeyboardMouse();
            for (auto &context : impl_->contexts)
                context.sticky.assigned.Reset();
        }
    }

    /** @copydoc InputRouter::PlayerForKeyboardMouse */
    std::optional<PlayerId> InputRouter::PlayerForKeyboardMouse() const noexcept {
        return impl_->keyboardMousePlayer;
    }

    void InputRouter::RemoveContext(const std::uint64_t token) noexcept {
        impl_->accessibility.CancelContext(token, true);
        if (impl_->textFocus.focusToken == token) {
            impl_->textFocus.focusToken = 0;
            impl_->textFocus.blockedFrame = true;
            impl_->textFocus.minimumCompositionRevision = Snapshot().compositionRevision + 1;
        }
        if (impl_->capture && impl_->capture->context == token)
            CancelCapture(CaptureCancellationReason::ContextRemoved);
        std::erase_if(impl_->contexts, [token](const Impl::Context &context) {
            return context.token == token;
        });
    }

    void InputRouter::ReleaseCapture(const std::uint64_t token) noexcept {
        if (impl_->capture && impl_->capture->token == token) {
            impl_->capture->owner->capturingRouter_ = nullptr;
            impl_->capture.reset();
        }
    }

    void InputRouter::OnCaptureOwnerDestroyed(const IInputCaptureOwner *owner) noexcept {
        if (impl_->capture && impl_->capture->owner == owner)
            impl_->capture.reset();
    }

    bool InputRouter::TokenActive(const std::uint64_t token) const noexcept {
        return std::ranges::any_of(impl_->contexts, [token](const Impl::Context &context) {
            return context.token == token;
        });
    }

    bool InputRouter::CaptureActive(const std::uint64_t token) const noexcept {
        return impl_->capture && impl_->capture->token == token;
    }

    InputContextToken::~InputContextToken() {
        Reset();
    }

    InputContextToken::InputContextToken(InputContextToken &&other) noexcept
        : router_(std::exchange(other.router_, nullptr)), token_(std::exchange(other.token_, 0)) {}

    InputContextToken &InputContextToken::operator=(InputContextToken &&other) noexcept {
        if (this != &other) {
            Reset();
            router_ = std::exchange(other.router_, nullptr);
            token_ = std::exchange(other.token_, 0);
        }
        return *this;
    }

    void InputContextToken::Reset() noexcept {
        if (router_)
            router_->RemoveContext(token_);
        router_ = nullptr;
        token_ = 0;
    }

    bool InputContextToken::IsActive() const noexcept {
        return router_ && router_->TokenActive(token_);
    }

    PointerCaptureToken::~PointerCaptureToken() {
        Release();
    }

    PointerCaptureToken::PointerCaptureToken(PointerCaptureToken &&other) noexcept
        : router_(std::exchange(other.router_, nullptr)), token_(std::exchange(other.token_, 0)) {}

    PointerCaptureToken &PointerCaptureToken::operator=(PointerCaptureToken &&other) noexcept {
        if (this != &other) {
            Release();
            router_ = std::exchange(other.router_, nullptr);
            token_ = std::exchange(other.token_, 0);
        }
        return *this;
    }

    void PointerCaptureToken::Release() noexcept {
        if (router_)
            router_->ReleaseCapture(token_);
        router_ = nullptr;
        token_ = 0;
    }

    bool PointerCaptureToken::IsActive() const noexcept {
        return router_ && router_->CaptureActive(token_);
    }

    /** @copydoc InputService::BeginFrame */
    void InputService::BeginFrame(const FrameNumber frame, const std::optional<InputSampleTime> sampleTime) {
        collector_.BeginFrame(frame, sampleTime);
    }

    RawInputCollector &InputService::Collector() noexcept {
        return collector_;
    }

    InputRouter &InputService::Router() noexcept {
        return router_;
    }

    const RawInputSnapshot &InputService::CommitFrame() {
        const RawInputSnapshot &snapshot = collector_.Commit();
        router_.BeginFrame(snapshot);
        return snapshot;
    }

    /** @copydoc GameplayInputFrameBuilder::GameplayInputFrameBuilder */
    GameplayInputFrameBuilder::GameplayInputFrameBuilder(ActionId move, ActionId look, ActionId jump, ActionId interact)
        : move_(std::move(move)), look_(std::move(look)), jump_(std::move(jump)), interact_(std::move(interact)) {}

    /** @copydoc GameplayInputFrameBuilder::Capture */
    void GameplayInputFrameBuilder::Capture(InputRouter &router, const InputContextToken &context, const std::optional<PlayerId> player) {
        const RawInputSnapshot &snapshot = router.Snapshot();
        if (hasCapturedFrame_ && capturedFrame_ == snapshot.frame)
            return;
        capturedFrame_ = snapshot.frame;
        hasCapturedFrame_ = true;
        if (!snapshot.window.focused || snapshot.focusLostThisFrame || !router.IsContextActive(context)) {
            ClearCapturedInput();
            lastCaptureStatus_ = ActionReadStatus::Unavailable;
            return;
        }
        RefreshSourceOwnership(router, context, player);
        InputRouter::ActivationEdges movement, jumping, interaction;
        const ActionEvidence move = router.ResolveAction(context, move_, player, &movement);
        const ActionEvidence look = router.ReadActionEvidence(context, look_, player);
        const ActionEvidence jump = router.ResolveAction(context, jump_, player, &jumping);
        const ActionEvidence interact = router.ResolveAction(context, interact_, player, &interaction);
        const bool continuous = snapshot.HasContinuousPointerDevice();
        pendingMove_.Include(movement, continuous, false);
        pendingJump_.Include(jumping, continuous, true);
        pendingInteract_.Include(interaction, continuous, true);
        LatchActions(move, look, jump, interact);
    }

    /** @copydoc GameplayInputFrameBuilder::RefreshSourceOwnership */
    void GameplayInputFrameBuilder::RefreshSourceOwnership(const InputRouter &router, const InputContextToken &context,
                                                           const std::optional<PlayerId> player) noexcept {
        const RoutingOwnership routing{.context = context.token_,
                                       .configuration = router.impl_->configurationRevision,
                                       .player = player,
                                       .gamepad = player.has_value() ? router.impl_->assignments.GamepadFor(*player) : std::nullopt,
                                       .playerAssignment = player ? router.impl_->playerAssignmentRevisions[*player] : 0};
        const auto sources = router.impl_->collection->CommittedGenerations(context.token_, player);
        if (const auto retained = std::ranges::equal(capturedSources_, sources,
                                                     [](const auto previous, const auto current) {
            return previous == 0 || previous == current;
        });
            capturedRouting_ != routing || !retained || (player && router.impl_->assignmentRevision == 0) ||
            router.impl_->accessibility.ClockReversed())
            ClearCapturedInput();
        capturedRouting_ = routing;
        capturedSources_ = sources;
    }

    /** @copydoc GameplayInputFrameBuilder::PendingActivation::Include */
    void GameplayInputFrameBuilder::PendingActivation::Include(const InputRouter::ActivationEdges &edges, const bool pointerContinuous,
                                                               const bool allowRepeat) noexcept {
        physical = physical || edges.pressed || (allowRepeat && edges.repeated);
        pointer = (pointerContinuous && pointer) || edges.pointerPressed || (allowRepeat && edges.pointerRepeated);
        collected = (collected & edges.present) | edges.activated;
    }

    /** @copydoc GameplayInputFrameBuilder::PendingActivation::Consume */
    bool GameplayInputFrameBuilder::PendingActivation::Consume() noexcept {
        const bool activated = physical || pointer || collected.any();
        *this = {};
        return activated;
    }

    /** @copydoc GameplayInputFrameBuilder::LatchActions */
    void GameplayInputFrameBuilder::LatchActions(const ActionEvidence &move, const ActionEvidence &look, const ActionEvidence &jump,
                                                 const ActionEvidence &interact) noexcept {
        for (const auto status : {move.status, look.status, jump.status, interact.status}) {
            if (status == ActionReadStatus::ClockUnavailable || status == ActionReadStatus::CapacityExceeded) {
                ClearCapturedInput();
                lastCaptureStatus_ = status;
                return;
            }
        }
        lastCaptureStatus_ = ActionReadStatus::Resolved;
        moveX_ = move.value.x;
        moveY_ = move.value.y;
        lookX_ = look.value.x;
        lookY_ = look.value.y;
        moveDown_ = move.value.down;
        pendingMoveReleased_ = pendingMoveReleased_ || move.value.released;
    }

    /** @copydoc GameplayInputFrameBuilder::LastCaptureStatus */
    ActionReadStatus GameplayInputFrameBuilder::LastCaptureStatus() const noexcept {
        return lastCaptureStatus_;
    }

    /** @copydoc GameplayInputFrameBuilder::Consume */
    GameplayInputFrame GameplayInputFrameBuilder::Consume(const SimulationTick tick) noexcept {
        return GameplayInputFrame{tick,
                                  moveX_,
                                  moveY_,
                                  lookX_,
                                  lookY_,
                                  pendingJump_.Consume(),
                                  pendingInteract_.Consume(),
                                  moveDown_,
                                  pendingMove_.Consume(),
                                  std::exchange(pendingMoveReleased_, false)};
    }

    /** @copydoc GameplayInputFrameBuilder::Reset */
    void GameplayInputFrameBuilder::Reset() noexcept {
        hasCapturedFrame_ = false;
        capturedRouting_ = {};
        capturedSources_.fill(0);
        lastCaptureStatus_ = ActionReadStatus::Unavailable;
        ClearCapturedInput();
    }

    /** @copydoc GameplayInputFrameBuilder::ClearCapturedInput */
    void GameplayInputFrameBuilder::ClearCapturedInput() noexcept {
        moveX_ = 0.0F;
        moveY_ = 0.0F;
        lookX_ = 0.0F;
        lookY_ = 0.0F;
        pendingJump_ = {};
        pendingInteract_ = {};
        pendingMove_ = {};
        moveDown_ = false;
        pendingMoveReleased_ = false;
    }

    void GameplayInputRecording::Record(const GameplayInputFrame &frame) {
        frames_.push_back(frame);
    }

    void GameplayInputRecording::ResetReplay() noexcept {
        replayIndex_ = 0;
    }

    std::optional<GameplayInputFrame> GameplayInputRecording::Next() {
        return replayIndex_ < frames_.size() ? std::optional{frames_[replayIndex_++]} : std::nullopt;
    }

    bool InputDeviceAssignments::Assign(const PlayerId player, const GamepadDeviceId gamepad) {
        if (!gamepad.IsValid())
            return false;
        Unassign(gamepad);
        std::erase_if(assignments_, [player](const auto &entry) {
            return entry.second == player;
        });
        assignments_.emplace_back(gamepad, player);
        return true;
    }

    void InputDeviceAssignments::Unassign(const GamepadDeviceId gamepad) noexcept {
        std::erase_if(assignments_, [gamepad](const auto &entry) {
            return entry.first == gamepad;
        });
    }

    void InputDeviceAssignments::RetainConnected(const std::span<const GamepadState> gamepads) noexcept {
        std::erase_if(assignments_, [gamepads](const auto &entry) {
            return std::ranges::none_of(gamepads, [&entry](const GamepadState &gamepad) {
                return gamepad.id == entry.first;
            });
        });
    }

    std::optional<PlayerId> InputDeviceAssignments::PlayerFor(const GamepadDeviceId gamepad) const noexcept {
        const auto found = std::ranges::find(assignments_, gamepad, &std::pair<GamepadDeviceId, PlayerId>::first);
        return found == assignments_.end() ? std::nullopt : std::optional{found->second};
    }

    /** @copydoc InputDeviceAssignments::GamepadFor */
    std::optional<GamepadDeviceId> InputDeviceAssignments::GamepadFor(const PlayerId player) const noexcept {
        const auto found = std::ranges::find(assignments_, player, &std::pair<GamepadDeviceId, PlayerId>::second);
        return found == assignments_.end() ? std::nullopt : std::optional{found->first};
    }

    VirtualGamepad::~VirtualGamepad() {
        Disconnect();
    }

    VirtualGamepad::VirtualGamepad(VirtualGamepad &&other) noexcept
        : collector_(std::exchange(other.collector_, nullptr)), id_(std::exchange(other.id_, {})) {}

    VirtualGamepad &VirtualGamepad::operator=(VirtualGamepad &&other) noexcept {
        if (this != &other) {
            Disconnect();
            collector_ = std::exchange(other.collector_, nullptr);
            id_ = std::exchange(other.id_, {});
        }
        return *this;
    }

    GamepadDeviceId VirtualGamepad::Connect(std::string name) {
        Disconnect();
        if (collector_ != nullptr)
            id_ = collector_->ConnectGamepad(std::move(name));
        return id_;
    }

    void VirtualGamepad::Disconnect() {
        if (collector_ != nullptr && id_.IsValid())
            (void)collector_->DisconnectGamepad(id_);
        id_ = {};
    }

    bool VirtualGamepad::Press(const GamepadButton button) {
        return collector_ != nullptr && id_.IsValid() && collector_->SetGamepadButton(id_, button, true);
    }

    bool VirtualGamepad::Release(const GamepadButton button) {
        return collector_ != nullptr && id_.IsValid() && collector_->SetGamepadButton(id_, button, false);
    }

    bool VirtualGamepad::SetAxis(const GamepadAxis axis, const float value) {
        return collector_ != nullptr && id_.IsValid() && collector_->SetGamepadAxis(id_, axis, value);
    }

    /** @copydoc VirtualGamepad::SetGyroscopeSample */
    bool VirtualGamepad::SetGyroscopeSample(const SensorSample sample) noexcept {
        return collector_ != nullptr && id_.IsValid() && collector_->SetGamepadGyroscopeSample(id_, sample);
    }
}  // namespace Horo::Input
