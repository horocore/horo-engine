#include "SdlInputBackend.h"

#include "Horo/Foundation/Utf8.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <unordered_map>

namespace Horo::Input {
    namespace {
        /** @brief Returns the exact SDL window for a window-local input event, or no ID for global device events. */
        std::optional<SDL_WindowID> EventWindowId(const SDL_Event &event) noexcept {
            switch (event.type) {
                case SDL_EVENT_KEY_DOWN:
                case SDL_EVENT_KEY_UP:
                    return event.key.windowID;
                case SDL_EVENT_TEXT_INPUT:
                    return event.text.windowID;
                case SDL_EVENT_TEXT_EDITING:
                    return event.edit.windowID;
                case SDL_EVENT_MOUSE_MOTION:
                    return event.motion.windowID;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                case SDL_EVENT_MOUSE_BUTTON_UP:
                    return event.button.windowID;
                case SDL_EVENT_MOUSE_WHEEL:
                    return event.wheel.windowID;
                case SDL_EVENT_FINGER_DOWN:
                case SDL_EVENT_FINGER_UP:
                case SDL_EVENT_FINGER_MOTION:
                case SDL_EVENT_FINGER_CANCELED:
                    return event.tfinger.windowID;
                case SDL_EVENT_WINDOW_FOCUS_GAINED:
                case SDL_EVENT_WINDOW_FOCUS_LOST:
                case SDL_EVENT_WINDOW_MOUSE_ENTER:
                case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                case SDL_EVENT_WINDOW_RESIZED:
                    return event.window.windowID;
                default:
                    return std::nullopt;
            }
        }

        const ErrorDomainId SdlInputDomain{"horo.input.sdl"};
        const ErrorCodeDescriptor MappingInvalid{SdlInputDomain,
                                                 ErrorCode{"input.mapping.invalid"},
                                                 ErrorSeverity::Error,
                                                 "Gamepad mapping record is invalid.",
                                                 "Correct the optional package mapping and retry installation.",
                                                 false,
                                                 true};
        const ErrorCodeDescriptor HapticsStaleDevice{SdlInputDomain,
                                                     ErrorCode{"input.haptics.stale_device"},
                                                     ErrorSeverity::Error,
                                                     "Gamepad is unavailable.",
                                                     "Reconnect the gamepad before requesting haptics.",
                                                     true,
                                                     true};
        const ErrorCodeDescriptor HapticsUnsupported{SdlInputDomain,
                                                     ErrorCode{"input.haptics.unsupported"},
                                                     ErrorSeverity::Error,
                                                     "Gamepad haptics are unsupported.",
                                                     "Use a device with haptics support.",
                                                     false,
                                                     true};
        const ErrorCodeDescriptor HapticsFailed{SdlInputDomain,
                                                ErrorCode{"input.haptics.failed"},
                                                ErrorSeverity::Error,
                                                "Gamepad haptics could not start.",
                                                "Verify the device connection and retry.",
                                                true,
                                                true};
        const ErrorCodeDescriptor HapticsInvalidEffect{SdlInputDomain,
                                                       ErrorCode{"input.haptics.invalid_effect"},
                                                       ErrorSeverity::Error,
                                                       "Gamepad rumble amplitudes must be finite values in [0, 1].",
                                                       "Correct the rumble request before retrying.",
                                                       false,
                                                       true};

        Key MapKey(const SDL_Scancode key) noexcept {
            using enum Key;
            if (key >= SDL_SCANCODE_A && key <= SDL_SCANCODE_Z)
                return static_cast<Key>(static_cast<int>(Key::A) + key - SDL_SCANCODE_A);
            if (key >= SDL_SCANCODE_1 && key <= SDL_SCANCODE_9)
                return static_cast<Key>(static_cast<int>(Key::Digit1) + key - SDL_SCANCODE_1);
            switch (key) {
                case SDL_SCANCODE_0:
                    return Digit0;
                case SDL_SCANCODE_ESCAPE:
                    return Escape;
                case SDL_SCANCODE_RETURN:
                    return Enter;
                case SDL_SCANCODE_TAB:
                    return Tab;
                case SDL_SCANCODE_SPACE:
                    return Space;
                case SDL_SCANCODE_BACKSPACE:
                    return Backspace;
                case SDL_SCANCODE_DELETE:
                    return Delete;
                case SDL_SCANCODE_LEFT:
                    return Left;
                case SDL_SCANCODE_RIGHT:
                    return Right;
                case SDL_SCANCODE_UP:
                    return Up;
                case SDL_SCANCODE_DOWN:
                    return Down;
                case SDL_SCANCODE_HOME:
                    return Home;
                case SDL_SCANCODE_END:
                    return End;
                case SDL_SCANCODE_PAGEUP:
                    return PageUp;
                case SDL_SCANCODE_PAGEDOWN:
                    return PageDown;
                case SDL_SCANCODE_F1:
                    return F1;
                case SDL_SCANCODE_F2:
                    return F2;
                case SDL_SCANCODE_F3:
                    return F3;
                case SDL_SCANCODE_F4:
                    return F4;
                case SDL_SCANCODE_F5:
                    return F5;
                case SDL_SCANCODE_F6:
                    return F6;
                case SDL_SCANCODE_F7:
                    return F7;
                case SDL_SCANCODE_F8:
                    return F8;
                case SDL_SCANCODE_F9:
                    return F9;
                case SDL_SCANCODE_F10:
                    return F10;
                case SDL_SCANCODE_F11:
                    return F11;
                case SDL_SCANCODE_F12:
                    return F12;
                case SDL_SCANCODE_EQUALS:
                    return Equal;
                case SDL_SCANCODE_MINUS:
                    return Minus;
                default:
                    return Unknown;
            }
        }

        std::optional<PointerButton> MapPointerButton(const std::uint8_t button) noexcept {
            using enum PointerButton;
            switch (button) {
                case SDL_BUTTON_LEFT:
                    return Primary;
                case SDL_BUTTON_RIGHT:
                    return Secondary;
                case SDL_BUTTON_MIDDLE:
                    return Middle;
                case SDL_BUTTON_X1:
                    return Auxiliary1;
                case SDL_BUTTON_X2:
                    return Auxiliary2;
                default:
                    return std::nullopt;
            }
        }

        std::optional<GamepadButton> MapGamepadButton(const std::uint8_t button) noexcept {
            using enum GamepadButton;
            switch (static_cast<SDL_GamepadButton>(button)) {
                case SDL_GAMEPAD_BUTTON_SOUTH:
                    return South;
                case SDL_GAMEPAD_BUTTON_EAST:
                    return East;
                case SDL_GAMEPAD_BUTTON_WEST:
                    return West;
                case SDL_GAMEPAD_BUTTON_NORTH:
                    return North;
                case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
                    return LeftShoulder;
                case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
                    return RightShoulder;
                case SDL_GAMEPAD_BUTTON_LEFT_STICK:
                    return LeftStick;
                case SDL_GAMEPAD_BUTTON_RIGHT_STICK:
                    return RightStick;
                case SDL_GAMEPAD_BUTTON_START:
                    return Start;
                case SDL_GAMEPAD_BUTTON_BACK:
                    return Select;
                case SDL_GAMEPAD_BUTTON_DPAD_UP:
                    return DPadUp;
                case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
                    return DPadDown;
                case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
                    return DPadLeft;
                case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
                    return DPadRight;
                default:
                    return std::nullopt;
            }
        }

        std::optional<GamepadAxis> MapGamepadAxis(const std::uint8_t axis) noexcept {
            using enum GamepadAxis;
            switch (static_cast<SDL_GamepadAxis>(axis)) {
                case SDL_GAMEPAD_AXIS_LEFTX:
                    return LeftX;
                case SDL_GAMEPAD_AXIS_LEFTY:
                    return LeftY;
                case SDL_GAMEPAD_AXIS_RIGHTX:
                    return RightX;
                case SDL_GAMEPAD_AXIS_RIGHTY:
                    return RightY;
                case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
                    return LeftTrigger;
                case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
                    return RightTrigger;
                default:
                    return std::nullopt;
            }
        }

        Error SdlError(const ErrorCodeDescriptor &descriptor, const char *fallback) {
            const char *native = SDL_GetError();
            return MakeError(descriptor, native != nullptr && *native != '\0' ? native : fallback);
        }
    }  // namespace

    struct SdlInputBackend::Impl {
        /** @brief Verified native activation, distinct from desired collection and retirement ownership. */
        enum class GyroscopeState {
            Disabled,
            Enabled,
            Failed
        };

        struct Device {
            GamepadDeviceId id;
            SDL_Gamepad *gamepad{nullptr};
            SDL_Joystick *joystick{nullptr};
            GyroscopeState gyroState{GyroscopeState::Disabled};
            bool gyroTouched{};         /**< This owner attempted a native state change and must retire it on close. */
            std::uint64_t gyroCutoff{}; /**< SDL event clock; never compared with the independent sensor clock. */
            std::uint64_t gyroEventTimestamp{};
            std::uint64_t gyroSensorTimestamp{};

            /** @brief Cancels this device's vibration before its input ownership is retired. */
            void StopRumble() const noexcept {
                if (gamepad)
                    (void)SDL_RumbleGamepad(gamepad, 0, 0, 0);
            }

            /** @brief Retires this owner's sensor interest before releasing either native device reference. */
            void Close() noexcept {
                if (gamepad) {
                    if (gyroTouched)
                        (void)SDL_SetGamepadSensorEnabled(gamepad, SDL_SENSOR_GYRO, false);
                    SDL_CloseGamepad(gamepad);
                    gamepad = nullptr;
                } else if (joystick) {
                    SDL_CloseJoystick(joystick);
                    joystick = nullptr;
                }
                gyroTouched = false;
            }
        };

        /** @brief Window-local native identity mapping; terminal slots cannot be reused within a collection frame. */
        struct TouchSlot final {
            SDL_TouchID device{};
            SDL_FingerID finger{};
            TouchContactId id;
            std::uint64_t timestamp{};
            bool terminal{};
        };

        RawInputCollector collector;
        std::unordered_map<SDL_JoystickID, Device> devices;
        WindowInputState windowState{};
        SDL_WindowID windowId{0};
        bool ownsTextInput{}; /**< Only sessions started by this adapter may be stopped during window retirement. */
        bool neutralizeOnBeginFrame{false};
        bool focusLossPending{};  /**< Keeps the neutral snapshot visible until commit. */
        bool deferredFocusGain{}; /**< A gain observed before the neutral snapshot committed. */
        std::array<TouchSlot, MaximumTouchContacts> touches{};
        std::uint64_t nextTouchGeneration{1};
        std::uint64_t lastTouchTimestamp{};
        int pointerWidth{};
        int pointerHeight{};
        bool touchAdmissionClosed{};
        bool gyroRequested{};
        bool gyroSyncPending{};
        bool deviceDiscoveryPending{true};

        void HandleKeyboardEvent(const SDL_Event &event);
        void HandlePointerEvent(const SDL_Event &event);
        void HandleWindowEvent(const SDL_Event &event);
        void AdmitWindowFocus() noexcept;
        void HandleGamepadEvent(const SDL_Event &event);
        void OpenAttachedDevices();
        void OpenGamepad(SDL_JoystickID native);
        void OpenRawJoystick(SDL_JoystickID native);
        void RemapGamepad(SDL_JoystickID native);
        void CloseDevice(SDL_JoystickID native);
        void HandleJoystickEvent(const SDL_Event &event);
        void HandleTouchEvent(const SDL_TouchFingerEvent &event);
        void CancelTouches(TouchCancellationReason reason) noexcept;
        void StopRumble() noexcept;
        void StopOwnedTextInput() noexcept;
        void ConfigureGyroscope(Device &device) noexcept;
        void SyncGyroscopes() noexcept;
        void HandleGyroscopeEvent(const SDL_GamepadSensorEvent &event) noexcept;
    };

    /** @brief Releases native text input without retaining a window pointer beyond its lifetime. */
    void SdlInputBackend::Impl::StopOwnedTextInput() noexcept {
        if (!ownsTextInput)
            return;
        ownsTextInput = false;
        collector.CancelTextComposition();
        if (auto *window = SDL_GetWindowFromID(windowId))
            SDL_StopTextInput(window);
    }

    /** @brief Cancels effects before the window or focus owner is retired. */
    void SdlInputBackend::Impl::StopRumble() noexcept {
        for (const auto &[nativeId, device] : devices) {
            static_cast<void>(nativeId);
            device.StopRumble();
        }
    }

    /** @brief Applies host interest at a collection boundary; native failure never permits publication. */
    void SdlInputBackend::Impl::ConfigureGyroscope(Device &device) noexcept {
        if (!device.gamepad || !SDL_GamepadHasSensor(device.gamepad, SDL_SENSOR_GYRO)) {
            (void)collector.SetGamepadGyroscopeSample(device.id, {});
            return;
        }
        const bool active = gyroRequested && windowId != 0 && windowState.focused;
        device.gyroCutoff = SDL_GetTicksNS();
        device.gyroEventTimestamp = device.gyroSensorTimestamp = 0;
        bool succeeded = true;
        if (active != (device.gyroState == GyroscopeState::Enabled) || device.gyroState == GyroscopeState::Failed) {
            device.gyroTouched = true;
            succeeded = SDL_SetGamepadSensorEnabled(device.gamepad, SDL_SENSOR_GYRO, active);
        }
        device.gyroState = !succeeded ? GyroscopeState::Failed : active ? GyroscopeState::Enabled : GyroscopeState::Disabled;
        const auto availability = !succeeded      ? SensorAvailability::NativeFailure
                                  : active        ? SensorAvailability::AwaitingSample
                                  : gyroRequested ? SensorAvailability::Suspended
                                                  : SensorAvailability::Disabled;
        (void)collector.SetGamepadGyroscopeSample(device.id, {.availability = availability});
    }

    /** @brief Runs native enable/disable only on explicit interest or window lifecycle changes. */
    void SdlInputBackend::Impl::SyncGyroscopes() noexcept {
        for (auto &[id, device] : devices) {
            (void)id;
            ConfigureGyroscope(device);
        }
        gyroSyncPending = false;
    }

    /** @brief Copies one current-incarnation SI sample; independent nanosecond clocks retain their own fences. */
    void SdlInputBackend::Impl::HandleGyroscopeEvent(const SDL_GamepadSensorEvent &event) noexcept {
        const auto found = devices.find(event.which);
        if (event.sensor != SDL_SENSOR_GYRO || found == devices.end())
            return;
        auto &device = found->second;
        if (device.gyroState != GyroscopeState::Enabled || !gyroRequested || !windowState.focused || windowId == 0 ||
            event.timestamp <= device.gyroCutoff || event.timestamp < device.gyroEventTimestamp ||
            event.sensor_timestamp < device.gyroSensorTimestamp)
            return;
        device.gyroEventTimestamp = event.timestamp;
        if (event.sensor_timestamp == 0 || event.sensor_timestamp > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) ||
            !std::ranges::all_of(event.data, [](const float value) {
            return std::isfinite(value);
        })) {
            (void)collector.SetGamepadGyroscopeSample(device.id, {.availability = SensorAvailability::NativeFailure});
            return;
        }
        device.gyroSensorTimestamp = event.sensor_timestamp;
        (void)collector.SetGamepadGyroscopeSample(device.id, {.availability = SensorAvailability::Available,
                                                              .value = {event.data[0], event.data[1], event.data[2]},
                                                              .timestampNanoseconds = static_cast<std::int64_t>(event.sensor_timestamp)});
    }

    /** @brief Closes the current native touch batch; later motion cannot revive cancelled slots. */
    void SdlInputBackend::Impl::CancelTouches(const TouchCancellationReason reason) noexcept {
        collector.CancelTouchContacts(reason);
        for (auto &touch : touches)
            touch.terminal = touch.id.IsValid();
        touchAdmissionClosed = true;
    }

    /** @brief Converts only exact-window native contacts into bounded owned physical incarnations. */
    void SdlInputBackend::Impl::HandleTouchEvent(const SDL_TouchFingerEvent &event) {
        if (touchAdmissionClosed || !windowState.focused || pointerWidth <= 0 || pointerHeight <= 0 || event.touchID == SDL_MOUSE_TOUCHID)
            return;
        if (!std::isfinite(event.x) || !std::isfinite(event.y) || event.touchID == 0 || event.timestamp < lastTouchTimestamp) {
            CancelTouches(TouchCancellationReason::MalformedSource);
            return;
        }
        lastTouchTimestamp = event.timestamp;
        auto found = std::ranges::find_if(touches, [&event](const TouchSlot &entry) {
            return entry.id.IsValid() && entry.device == event.touchID && entry.finger == event.fingerID;
        });
        if (event.type == SDL_EVENT_FINGER_DOWN) {
            if (found != touches.end()) {
                CancelTouches(TouchCancellationReason::MalformedSource);
                return;
            }
            found = std::ranges::find_if(touches, [](const TouchSlot &entry) {
                return !entry.id.IsValid();
            });
            if (found == touches.end() || nextTouchGeneration == std::numeric_limits<std::uint64_t>::max()) {
                CancelTouches(TouchCancellationReason::CapacityExceeded);
                return;
            }
            const auto slot = static_cast<std::uint64_t>(found - touches.begin()) + 1;
            *found = {event.touchID, event.fingerID, {slot, nextTouchGeneration++}, event.timestamp, false};
        } else if (found == touches.end() || found->terminal)
            return;  // Stale motion/release never manufactures a new contact.
        if (event.timestamp < found->timestamp) {
            CancelTouches(TouchCancellationReason::MalformedSource);
            return;
        }
        found->timestamp = event.timestamp;
        // SDL normalized coordinates are deliberately not clamped: captured fingers may leave the window.
        if (const auto collected =
                collector.SetTouchContact(found->id, event.x * static_cast<float>(pointerWidth),
                                          event.y * static_cast<float>(pointerHeight), event.type != SDL_EVENT_FINGER_UP);
            collected != TouchCollectionStatus::Accepted) {
            CancelTouches(collected == TouchCollectionStatus::CapacityExceeded ? TouchCancellationReason::CapacityExceeded
                                                                               : TouchCancellationReason::MalformedSource);
            return;
        }
        if (event.type == SDL_EVENT_FINGER_CANCELED)
            (void)collector.CancelTouchContact(found->id);
        found->terminal = event.type == SDL_EVENT_FINGER_UP || event.type == SDL_EVENT_FINGER_CANCELED;
    }

    /** @brief Applies keyboard, text-input, and text-composition events to the collector. */
    void SdlInputBackend::Impl::HandleKeyboardEvent(const SDL_Event &event) {
        switch (event.type) {
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
                if (!event.key.repeat)
                    collector.SetKey(MapKey(event.key.scancode), event.key.down);
                collector.SetModifiers(ModifierState{
                    .control = (event.key.mod & SDL_KMOD_CTRL) != 0,
                    .shift = (event.key.mod & SDL_KMOD_SHIFT) != 0,
                    .alt = (event.key.mod & SDL_KMOD_ALT) != 0,
                    .command = (event.key.mod & SDL_KMOD_GUI) != 0,
                });
                break;
            case SDL_EVENT_TEXT_INPUT:
                if (event.text.text)
                    collector.AppendText(event.text.text);
                break;
            case SDL_EVENT_TEXT_EDITING:
                collector.SetTextComposition(event.edit.text != nullptr ? event.edit.text : "", event.edit.start, event.edit.length);
                break;
            default:
                break;
        }
    }

    /** @brief Applies pointer motion, buttons, wheel, and device presence events to the collector. */
    void SdlInputBackend::Impl::HandlePointerEvent(const SDL_Event &event) {
        switch (event.type) {
            case SDL_EVENT_MOUSE_MOTION:
                if (event.motion.which == SDL_TOUCH_MOUSEID)
                    break;
                collector.SetPointerPosition(event.motion.x, event.motion.y);
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (event.button.which == SDL_TOUCH_MOUSEID)
                    break;
                if (const auto button = MapPointerButton(event.button.button))
                    collector.SetPointerButton(*button, event.button.down);
                collector.SetPointerPosition(event.button.x, event.button.y);
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                if (event.wheel.which == SDL_TOUCH_MOUSEID)
                    break;
                collector.AddPointerWheel(event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.x : event.wheel.x,
                                          event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y : event.wheel.y);
                break;
            case SDL_EVENT_MOUSE_ADDED:
                windowState.pointerDeviceAvailable = true;
                collector.SetWindowState(windowState);
                break;
            case SDL_EVENT_MOUSE_REMOVED:
                // The public snapshot intentionally does not expose SDL mouse IDs. A
                // removal conservatively invalidates the active pointer capture; a
                // subsequent add event restores pointer availability.
                windowState.pointerDeviceAvailable = false;
                collector.SetWindowState(windowState);
                break;
            default:
                break;
        }
    }

    /** @brief Resumes collection for the current window after its focus cutoff. */
    void SdlInputBackend::Impl::AdmitWindowFocus() noexcept {
        deferredFocusGain = false;
        windowState.focused = true;
        collector.SetWindowState(windowState);
        SyncGyroscopes();
    }

    /** @brief Applies window focus and hover events to the collector. */
    void SdlInputBackend::Impl::HandleWindowEvent(const SDL_Event &event) {
        switch (event.type) {
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
                if (focusLossPending)
                    deferredFocusGain = true;
                else
                    AdmitWindowFocus();
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                focusLossPending = true;
                deferredFocusGain = false;
                StopOwnedTextInput();
                StopRumble();
                collector.Neutralize();
                CancelTouches(TouchCancellationReason::SurfaceLost);
                windowState.focused = false;
                collector.SetWindowState(windowState);
                SyncGyroscopes();
                break;
            case SDL_EVENT_WINDOW_MOUSE_ENTER:
                windowState.pointerInside = true;
                collector.SetWindowState(windowState);
                break;
            case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                windowState.pointerInside = false;
                collector.SetWindowState(windowState);
                break;
            case SDL_EVENT_WINDOW_RESIZED:
                pointerWidth = event.window.data1;
                pointerHeight = event.window.data2;
                CancelTouches(TouchCancellationReason::SurfaceLost);
                break;
            default:
                break;
        }
    }

    /** @brief Opens a canonical device, replacing a raw fallback only after native admission succeeds. */
    void SdlInputBackend::Impl::OpenGamepad(const SDL_JoystickID native) {
        const auto existing = devices.find(native);
        if (existing != devices.end() && existing->second.gamepad)
            return;
        SDL_Gamepad *gamepad = SDL_OpenGamepad(native);
        if (!gamepad)
            return;
        if (existing != devices.end()) {
            (void)collector.DisconnectGamepad(existing->second.id);
            SDL_CloseJoystick(existing->second.joystick);
            devices.erase(existing);
        }
        const char *name = SDL_GetGamepadName(gamepad);
        const GamepadDeviceId id = collector.ConnectGamepad(name ? name : "SDL Gamepad", true);
        if (!id.IsValid()) {
            SDL_CloseGamepad(gamepad);
            return;
        }
        const auto [opened, inserted] = devices.try_emplace(native, id, gamepad, nullptr);
        (void)inserted;
        ConfigureGyroscope(opened->second);
    }

    /** @brief Opens an unmapped joystick with the same bounded raw controls as a queued add event. */
    void SdlInputBackend::Impl::OpenRawJoystick(const SDL_JoystickID native) {
        if (devices.contains(native) || SDL_IsGamepad(native))
            return;
        SDL_Joystick *joystick = SDL_OpenJoystick(native);
        if (!joystick)
            return;
        const char *name = SDL_GetJoystickName(joystick);
        const auto buttons = static_cast<std::size_t>(std::clamp(SDL_GetNumJoystickButtons(joystick), 0, 256));
        const auto axes = static_cast<std::size_t>(std::clamp(SDL_GetNumJoystickAxes(joystick), 0, 256));
        const GamepadDeviceId id = collector.ConnectGamepad(name ? name : "SDL Joystick", false, buttons, axes);
        if (!id.IsValid()) {
            SDL_CloseJoystick(joystick);
            return;
        }
        devices.try_emplace(native, id, nullptr, joystick);
    }

    /** @brief Admits attached devices once SDL can enumerate them, even if another owner drained their add events. */
    void SdlInputBackend::Impl::OpenAttachedDevices() {
        if (SDL_WasInit(SDL_INIT_GAMEPAD) == 0)
            return;
        int count{};
        const std::unique_ptr<SDL_JoystickID[], decltype(&SDL_free)> nativeIds{SDL_GetJoysticks(&count), &SDL_free};
        if (!nativeIds)
            return;
        deviceDiscoveryPending = false;
        for (int index = 0; index < count; ++index) {
            const auto native = nativeIds[static_cast<std::size_t>(index)];
            if (SDL_IsGamepad(native))
                OpenGamepad(native);
            else
                OpenRawJoystick(native);
        }
    }

    /** @brief Retires old mapping ownership and effects before issuing a fresh canonical incarnation. */
    void SdlInputBackend::Impl::RemapGamepad(const SDL_JoystickID native) {
        const auto found = devices.find(native);
        if (found == devices.end() || !found->second.gamepad)
            return;
        found->second.StopRumble();
        (void)collector.DisconnectGamepad(found->second.id);
        const char *name = SDL_GetGamepadName(found->second.gamepad);
        found->second.id = collector.ConnectGamepad(name ? name : "SDL Gamepad", true);
        if (!found->second.id.IsValid()) {
            found->second.Close();
            devices.erase(found);
        } else {
            ConfigureGyroscope(found->second);
        }
    }

    /** @brief Removes exactly one native incarnation, regardless of which removal event arrives first. */
    void SdlInputBackend::Impl::CloseDevice(const SDL_JoystickID native) {
        auto retired = devices.extract(native);
        if (retired.empty())
            return;
        auto &device = retired.mapped();
        (void)collector.DisconnectGamepad(device.id);
        device.StopRumble();
        device.Close();
    }

    /** @brief Applies native lifecycle events and forwards canonical button/axis state. */
    void SdlInputBackend::Impl::HandleGamepadEvent(const SDL_Event &event) {
        switch (event.type) {
            case SDL_EVENT_GAMEPAD_ADDED:
                OpenGamepad(event.gdevice.which);
                break;
            case SDL_EVENT_GAMEPAD_REMAPPED:
                RemapGamepad(event.gdevice.which);
                break;
            case SDL_EVENT_GAMEPAD_REMOVED: {
                const auto native = event.gdevice.which;
                const auto found = devices.find(native);
                if (found != devices.end() && found->second.gamepad) {
                    CloseDevice(native);
                    // SDL also emits this event when a connected joystick loses its mapping.
                    OpenRawJoystick(native);
                }
                break;
            }
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            case SDL_EVENT_GAMEPAD_BUTTON_UP:
                if (const auto found = devices.find(event.gbutton.which); found != devices.end() && found->second.gamepad)
                    if (const auto button = MapGamepadButton(event.gbutton.button))
                        (void)collector.SetGamepadButton(found->second.id, *button, event.gbutton.down);
                break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:
                if (const auto found = devices.find(event.gaxis.which); found != devices.end() && found->second.gamepad)
                    if (const auto axis = MapGamepadAxis(event.gaxis.axis)) {
                        const float normalized = event.gaxis.value < 0 ? static_cast<float>(event.gaxis.value) / 32768.0F
                                                                       : static_cast<float>(event.gaxis.value) / 32767.0F;
                        (void)collector.SetGamepadAxis(found->second.id, *axis, normalized);
                    }
                break;
            default:
                break;
        }
    }

    /** @brief Opens and closes raw joysticks and forwards their raw button and axis state. */
    void SdlInputBackend::Impl::HandleJoystickEvent(const SDL_Event &event) {
        switch (event.type) {
            case SDL_EVENT_JOYSTICK_ADDED:
                OpenRawJoystick(event.jdevice.which);
                break;
            case SDL_EVENT_JOYSTICK_REMOVED:
                CloseDevice(event.jdevice.which);
                break;
            case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
            case SDL_EVENT_JOYSTICK_BUTTON_UP:
                if (const auto found = devices.find(event.jbutton.which); found != devices.end() && found->second.joystick)
                    (void)collector.SetRawGamepadButton(found->second.id, event.jbutton.button, event.jbutton.down);
                break;
            case SDL_EVENT_JOYSTICK_AXIS_MOTION:
                if (const auto found = devices.find(event.jaxis.which); found != devices.end() && found->second.joystick) {
                    const float normalized = event.jaxis.value < 0 ? static_cast<float>(event.jaxis.value) / 32768.0F
                                                                   : static_cast<float>(event.jaxis.value) / 32767.0F;
                    (void)collector.SetRawGamepadAxis(found->second.id, event.jaxis.axis, normalized);
                }
                break;
            default:
                break;
        }
    }

    SdlInputBackend::SdlInputBackend() : impl_(std::make_unique<Impl>()) {}

    SdlInputBackend::~SdlInputBackend() {
        impl_->StopOwnedTextInput();
        impl_->StopRumble();
        for (auto &[nativeId, device] : impl_->devices) {
            static_cast<void>(nativeId);
            device.Close();
        }
    }

    void SdlInputBackend::BeginFrame(const FrameNumber frame) {
        impl_->collector.BeginFrame(frame, InputSampleTime{SDL_GetTicksNS() / 1000});
        for (auto &touch : impl_->touches)
            if (touch.terminal)
                touch = {};
        impl_->touchAdmissionClosed = false;
        if (impl_->neutralizeOnBeginFrame) {
            impl_->collector.Neutralize();
            impl_->collector.SetWindowState(impl_->windowState);
            impl_->neutralizeOnBeginFrame = false;
        }
        if (impl_->deferredFocusGain && !impl_->focusLossPending)
            impl_->AdmitWindowFocus();
        if (impl_->gyroSyncPending)
            impl_->SyncGyroscopes();
        if (impl_->deviceDiscoveryPending)
            impl_->OpenAttachedDevices();
    }

    /** @copydoc SdlInputBackend::SetGamepadGyroscopeEnabled */
    void SdlInputBackend::SetGamepadGyroscopeEnabled(const bool enabled) noexcept {
        if (impl_->gyroRequested != enabled) {
            impl_->gyroRequested = enabled;
            impl_->gyroSyncPending = true;
        }
    }

    /** @copydoc SdlInputBackend::BindWindow */
    void SdlInputBackend::BindWindow(const SDL_WindowID windowId) noexcept {
        if (impl_->windowId == windowId)
            return;
        impl_->StopOwnedTextInput();
        impl_->StopRumble();
        impl_->collector.Neutralize();
        impl_->CancelTouches(TouchCancellationReason::SurfaceLost);
        impl_->windowId = windowId;
        impl_->focusLossPending = false;
        impl_->deferredFocusGain = false;
        impl_->pointerWidth = 0;
        impl_->pointerHeight = 0;
        impl_->windowState.focused = false;
        impl_->windowState.pointerInside = false;
        if (auto *window = windowId != 0 ? SDL_GetWindowFromID(windowId) : nullptr) {
            (void)SDL_GetWindowSize(window, &impl_->pointerWidth, &impl_->pointerHeight);
            const auto flags = SDL_GetWindowFlags(window);
            impl_->windowState.focused = (flags & SDL_WINDOW_INPUT_FOCUS) != 0;
            impl_->windowState.pointerInside = (flags & SDL_WINDOW_MOUSE_FOCUS) != 0;
        }
        impl_->collector.SetWindowState(impl_->windowState);
        impl_->neutralizeOnBeginFrame = true;
        impl_->gyroSyncPending = true;
    }

    void SdlInputBackend::ProcessEvent(const SDL_Event &event) {
        if (const auto eventWindow = EventWindowId(event); eventWindow && (impl_->windowId == 0 || *eventWindow != impl_->windowId))
            return;
        switch (event.type) {
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
            case SDL_EVENT_TEXT_INPUT:
            case SDL_EVENT_TEXT_EDITING:
                impl_->HandleKeyboardEvent(event);
                break;
            case SDL_EVENT_MOUSE_MOTION:
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
            case SDL_EVENT_MOUSE_WHEEL:
            case SDL_EVENT_MOUSE_ADDED:
            case SDL_EVENT_MOUSE_REMOVED:
                impl_->HandlePointerEvent(event);
                break;
            case SDL_EVENT_FINGER_DOWN:
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_MOTION:
            case SDL_EVENT_FINGER_CANCELED:
                impl_->HandleTouchEvent(event.tfinger);
                break;
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
            case SDL_EVENT_WINDOW_FOCUS_LOST:
            case SDL_EVENT_WINDOW_MOUSE_ENTER:
            case SDL_EVENT_WINDOW_MOUSE_LEAVE:
            case SDL_EVENT_WINDOW_RESIZED:
                impl_->HandleWindowEvent(event);
                break;
            case SDL_EVENT_GAMEPAD_ADDED:
            case SDL_EVENT_GAMEPAD_REMOVED:
            case SDL_EVENT_GAMEPAD_REMAPPED:
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            case SDL_EVENT_GAMEPAD_BUTTON_UP:
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:
                impl_->HandleGamepadEvent(event);
                break;
            case SDL_EVENT_GAMEPAD_SENSOR_UPDATE:
                impl_->HandleGyroscopeEvent(event.gsensor);
                break;
            case SDL_EVENT_JOYSTICK_ADDED:
            case SDL_EVENT_JOYSTICK_REMOVED:
            case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
            case SDL_EVENT_JOYSTICK_BUTTON_UP:
            case SDL_EVENT_JOYSTICK_AXIS_MOTION:
                impl_->HandleJoystickEvent(event);
                break;
            default:
                break;
        }
    }

    /** @copydoc SdlInputBackend::PollEvents */
    void SdlInputBackend::PollEvents() {
        SDL_Event event;
        while (SDL_PollEvent(&event))
            ProcessEvent(event);
    }

    const RawInputSnapshot &SdlInputBackend::Commit() {
        impl_->focusLossPending = false;
        return impl_->collector.Commit();
    }

    RawInputCollector &SdlInputBackend::Collector() noexcept {
        return impl_->collector;
    }

    /** @copydoc SdlInputBackend::Haptics */
    IGamepadHaptics *SdlInputBackend::Haptics() noexcept {
        return this;
    }

    /** @copydoc SdlInputBackend::InstallGamepadMapping */
    Result<void> SdlInputBackend::InstallGamepadMapping(const std::string_view mapping) {
        if (mapping.empty() || mapping.size() > 4096 || mapping.find_first_of(std::string_view{"\0\r\n", 3}) != std::string_view::npos ||
            !IsValidUtf8ScalarSequence(mapping))
            return Result<void>::Failure(MakeError(MappingInvalid));
        const std::string owned{mapping};
        if (SDL_AddGamepadMapping(owned.c_str()) < 0)
            return Result<void>::Failure(SdlError(MappingInvalid, "SDL rejected the optional gamepad mapping."));
        impl_->deviceDiscoveryPending = true;
        return Result<void>::Success();
    }

    /** @copydoc SdlInputBackend::StartTextInput */
    bool SdlInputBackend::StartTextInput(SDL_Window *window, const SdlTextInputArea area) const noexcept {
        if (!SetTextInputArea(window, area) || !SDL_StartTextInput(window))
            return false;
        impl_->ownsTextInput = true;
        return true;
    }

    /** @copydoc SdlInputBackend::SetTextInputArea */
    bool SdlInputBackend::SetTextInputArea(SDL_Window *window, const SdlTextInputArea area) const noexcept {
        if (window == nullptr || impl_->windowId == 0 || SDL_GetWindowID(window) != impl_->windowId || !impl_->windowState.focused ||
            area.width <= 0 || area.height <= 0 || (!impl_->ownsTextInput && SDL_TextInputActive(window)))
            return false;
        const SDL_Rect nativeArea{area.x, area.y, area.width, area.height};
        return SDL_SetTextInputArea(window, &nativeArea, 0);
    }

    /** @copydoc SdlInputBackend::StopTextInput */
    void SdlInputBackend::StopTextInput(SDL_Window *window) const noexcept {
        if (window != nullptr && impl_->windowId != 0 && SDL_GetWindowID(window) == impl_->windowId)
            impl_->StopOwnedTextInput();
    }

    Result<void> SdlInputBackend::PlayRumble(const GamepadDeviceId id, const RumbleEffect effect) {
        if (!id.IsValid())
            return Result<void>::Failure(MakeError(HapticsStaleDevice));
        if (!std::isfinite(effect.lowFrequency) || !std::isfinite(effect.highFrequency) || effect.lowFrequency < 0.0F ||
            effect.lowFrequency > 1.0F || effect.highFrequency < 0.0F || effect.highFrequency > 1.0F)
            return Result<void>::Failure(MakeError(HapticsInvalidEffect));
        const auto found = std::ranges::find_if(impl_->devices, [id](const auto &entry) {
            return entry.second.id == id;
        });
        if (found == impl_->devices.end())
            return Result<void>::Failure(SdlError(HapticsStaleDevice, "Gamepad is unavailable."));
        if (!found->second.gamepad ||
            !SDL_GetBooleanProperty(SDL_GetGamepadProperties(found->second.gamepad), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false))
            return Result<void>::Failure(SdlError(HapticsUnsupported, "Gamepad haptics are unsupported."));
        if (!impl_->windowState.focused && (effect.lowFrequency != 0.0F || effect.highFrequency != 0.0F))
            return Result<void>::Failure(MakeError(HapticsFailed, "Gamepad haptics require window focus."));
        const auto toAmplitude = [](const float value) {
            return static_cast<std::uint16_t>(std::clamp(value, 0.0F, 1.0F) * 65535.0F);
        };
        if (const bool rumbleOk = SDL_RumbleGamepad(found->second.gamepad, toAmplitude(effect.lowFrequency),
                                                    toAmplitude(effect.highFrequency), effect.durationMilliseconds);
            !rumbleOk)
            return Result<void>::Failure(SdlError(HapticsFailed, "Unable to start gamepad rumble."));
        return Result<void>::Success();
    }

    Result<void> SdlInputBackend::Stop(const GamepadDeviceId id) {
        return PlayRumble(id, {});
    }
}  // namespace Horo::Input
