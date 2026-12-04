#pragma once

/** @file InputPresentation.h @brief Portable binding values and canonical control labels. */

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace Horo::Input {
    /** @brief Stable physical-key identity independent of a native window API. */
    enum class Key : std::uint16_t {
        Unknown,
        A,
        B,
        C,
        D,
        E,
        F,
        G,
        H,
        I,
        J,
        K,
        L,
        M,
        N,
        O,
        P,
        Q,
        R,
        S,
        T,
        U,
        V,
        W,
        X,
        Y,
        Z,
        Digit0,
        Digit1,
        Digit2,
        Digit3,
        Digit4,
        Digit5,
        Digit6,
        Digit7,
        Digit8,
        Digit9,
        Escape,
        Enter,
        Tab,
        Space,
        Backspace,
        Delete,
        Left,
        Right,
        Up,
        Down,
        Home,
        End,
        PageUp,
        PageDown,
        F1,
        F2,
        F3,
        F4,
        F5,
        F6,
        F7,
        F8,
        F9,
        F10,
        F11,
        F12,
        Equal,
        Minus,
        Count,
    };

    /** @brief Backend-neutral pointer buttons used by snapshots and bindings. */
    enum class PointerButton : std::uint8_t {
        Primary,
        Secondary,
        Middle,
        Auxiliary1,
        Auxiliary2,
        Count,
    };

    /** @brief Canonical gamepad buttons shared by every mapped backend. */
    enum class GamepadButton : std::uint8_t {
        South,
        East,
        West,
        North,
        LeftShoulder,
        RightShoulder,
        LeftStick,
        RightStick,
        Start,
        Select,
        DPadUp,
        DPadDown,
        DPadLeft,
        DPadRight,
        Count,
    };

    /** @brief Canonical normalized gamepad axes shared by every mapped backend. */
    enum class GamepadAxis : std::uint8_t {
        LeftX,
        LeftY,
        RightX,
        RightY,
        LeftTrigger,
        RightTrigger,
        Count,
    };

    /** @brief Logical keyboard modifier state for the committed frame. */
    struct ModifierState {
        bool control{false};
        bool shift{false};
        bool alt{false};
        bool command{false};
        [[nodiscard]] friend constexpr bool operator==(const ModifierState &, const ModifierState &) noexcept = default;
    };

    /** @brief Slot plus session generation handle that rejects stale device access. */
    struct GamepadDeviceId {
        std::uint32_t slot{0};
        std::uint64_t sessionGeneration{0};

        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return sessionGeneration != 0;
        }

        [[nodiscard]] friend constexpr bool operator==(GamepadDeviceId, GamepadDeviceId) noexcept = default;
    };

    /** @brief Physical or virtual source represented by an input binding. */
    enum class BindingControlKind : std::uint8_t {
        Key,
        PointerButton,
        PointerWheelX,
        PointerWheelY,
        GamepadButton,
        GamepadAxis,
        RawGamepadButton,
        RawGamepadAxis,
        GyroscopeAxis, /**< Explicit platform or assigned-controller motion source. */
    };
    /** @brief Axis range and deadzone transformation applied before action aggregation. */
    enum class DeadzoneKind : std::uint8_t {
        None = 0,
        Axial = 1,
        Radial = 2,
        Threshold = 3,
        UnipolarFromNegativeOne = 4, /**< Raw [-1, 1] with -1 rest becomes [0, 1] before axial deadzone. */
        UnipolarFromPositiveOne = 5  /**< Raw [-1, 1] with +1 rest becomes [0, 1] before axial deadzone. */
    };

    /** @brief Deterministic mapping policy; durations use the owner's monotonic microsecond clock. */
    struct DigitalAffordancePolicy final {
        bool toggle{};
        std::uint64_t holdMicroseconds{};
        bool repeat{};
        std::uint64_t repeatDelayMicroseconds{400000};
        std::uint64_t repeatIntervalMicroseconds{100000};
        /** @brief Checks bounded hold/delay and positive bounded repeat interval. @return True when admitted. */
        [[nodiscard]] bool IsValid() const noexcept;
        [[nodiscard]] bool operator==(const DigitalAffordancePolicy &) const noexcept = default;
    };

    /** @brief Inert per-binding semantic accessibility policy; never rewrites raw input facts. */
    struct BindingAccessibilityPolicy final {
        DigitalAffordancePolicy digital;
        bool stickyModifiers{};
        /** @brief Checks the bounded digital policy. @return Whether all policy fields are admitted. */
        [[nodiscard]] bool IsValid() const noexcept;
        /** @brief Reports whether semantic interpretation is requested. @return True for toggle, hold, repeat or sticky modifiers. */
        [[nodiscard]] bool IsEnabled() const noexcept;
        [[nodiscard]] bool operator==(const BindingAccessibilityPolicy &) const noexcept = default;
    };

    /** @brief Native device-coordinate component; no camera/screen orientation is inferred. */
    enum class SensorAxis : std::uint8_t {
        X,
        Y,
        Z,
        Count
    };

    /** @brief Physical motion source; unavailable sources never fall back to another sensor. */
    enum class GyroscopeSource : std::uint8_t {
        Platform,
        Gamepad,
        Count
    };

    /** @brief Gyroscope normalization before the ordinary binding deadzone, scale and component projection.
     * @details The platform supplies radians/second in its documented device coordinates. A magnitude equal
     * to radiansPerSecondAtFullScale produces a unit axis; scale supplies sensitivity/inversion. This is a
     * rate control like a stick, never an integrated angle or frame-dependent mouse delta. The gameplay
     * owner applies its normal tick duration. Unavailable samples contribute zero without enabling sensors.
     */
    struct GyroscopeBindingPolicy final {
        SensorAxis axis{SensorAxis::X};
        float radiansPerSecondAtFullScale{1.0F};
        GyroscopeSource source{GyroscopeSource::Platform}; /**< Gamepad uses the ordinary exact player/device filter. */
        /** @brief Checks the source, axis and finite inclusive [0.001, 1000] rad/s calibration. @return Whether admitted. */
        [[nodiscard]] bool IsValid() const noexcept;
        [[nodiscard]] bool operator==(const GyroscopeBindingPolicy &) const noexcept = default;
    };

    /** @brief Typed binding from one control, modifiers, or chord into an action component. */
    struct InputBinding {
        BindingControlKind kind{BindingControlKind::Key};
        Key key{Key::Unknown};
        PointerButton pointerButton{PointerButton::Primary};
        GamepadButton gamepadButton{GamepadButton::South};
        GamepadAxis gamepadAxis{GamepadAxis::LeftX};
        std::uint16_t rawControl{0};
        std::array<Key, 4> chord{};
        std::uint8_t chordSize{0};
        ModifierState requiredModifiers{};
        float scale{1.0F};
        std::uint8_t component{0};
        DeadzoneKind deadzoneKind{DeadzoneKind::None};
        float deadzone{0.0F};
        float digitalThreshold{
            0.5F}; /**< Nonzero filtered axes at/above this magnitude are held; zero remains neutral even at threshold zero. */
        BindingAccessibilityPolicy accessibility; /**< Digital-action semantic interpretation, persisted by the canonical profile codec. */
        GyroscopeBindingPolicy gyroscope;         /**< Used only by GyroscopeAxis; other controls retain its neutral default. */
        [[nodiscard]] friend bool operator==(const InputBinding &, const InputBinding &) noexcept = default;
    };

    /** @brief Presentation modality derived from eligible semantic input, never device assignment. */
    enum class InputModality : std::uint8_t {
        Unknown,
        KeyboardMouse,
        Gamepad,
        Touch,
        Pen,
        Accessibility,
        Motion /**< Platform motion sensor, without implied gamepad or player assignment. */
    };

    /** @brief Stable canonical control identity; glyph packages may realize it without owning input. */
    struct InputGlyphId {
        BindingControlKind kind{BindingControlKind::Key};
        std::uint16_t control{};
        [[nodiscard]] friend constexpr bool operator==(InputGlyphId, InputGlyphId) noexcept = default;
    };

    /** @brief Copied canonical binding and exact device generation supplying a routed action. */
    struct ActionSource {
        InputModality modality{InputModality::Unknown};
        InputGlyphId glyph;
        std::optional<GamepadDeviceId> gamepad;
        [[nodiscard]] friend constexpr bool operator==(const ActionSource &, const ActionSource &) noexcept = default;
    };

    /** @brief Glyph realization availability, independent of navigation capability. */
    enum class InputGlyphSupport : std::uint8_t {
        CanonicalLabel,
        Unsupported
    };

    /** @brief Borrowed presentation text; canonical fallback has static storage and needs no icon package. */
    struct InputGlyphPresentation {
        InputGlyphId id;
        InputGlyphSupport support{InputGlyphSupport::Unsupported};
        std::string_view label;
    };

    /** @brief Optional host-composed package presentation, independent of physical mapping and semantic routing. */
    class IInputGlyphProvider {
    public:
        virtual ~IInputGlyphProvider() = default;
        /** @brief Resolves one canonical control using package-owned labels.
         * @param id Stable control identity. @param device Exact device generation, when available.
         * @return Borrowed presentation, or Unsupported. All returned storage must outlive its consumers.
         * @pre The host retains the provider and its package lease while any descriptor or presentation borrows them.
         */
        [[nodiscard]] virtual InputGlyphPresentation Resolve(InputGlyphId id, std::optional<GamepadDeviceId> device) const noexcept = 0;
    };

    /** @brief Resolves a typed binding to a stable canonical source. @param binding Effective binding. @param device Exact gamepad when
     * known. @return Copied source, including numbered raw-gamepad controls. */
    [[nodiscard]] ActionSource CanonicalActionSource(const InputBinding &binding, std::optional<GamepadDeviceId> device = {}) noexcept;
    /** @brief Resolves a glyph without allocation or device-name checks. @param id Stable canonical control. @return Static label or typed
     * Unsupported. */
    [[nodiscard]] InputGlyphPresentation CanonicalGlyph(InputGlyphId id) noexcept;
    /** @brief Resolves optional package presentation with canonical text fallback.
     * @param id Stable control identity. @param provider Borrowed host-pinned provider, or nullptr.
     * @param device Exact source device generation, when available.
     * @return Provider text for the same supported identity, otherwise canonical text. No allocation or persistent identity changes occur.
     */
    [[nodiscard]] InputGlyphPresentation ResolveInputGlyph(InputGlyphId id, const IInputGlyphProvider *provider = nullptr,
                                                           std::optional<GamepadDeviceId> device = {}) noexcept;
}  // namespace Horo::Input
