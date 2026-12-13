#include "SdlInputTestSupport.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <limits>
#include <optional>

namespace {
    using namespace Horo::Input;

    struct NativeVirtualPad final {
        SDL_JoystickID native{};
        SDL_Joystick *joystick{};
        Uint16 low{};
        Uint16 high{};
        std::string name;

        explicit NativeVirtualPad(const bool canonical, const bool rumble = true) {
            static unsigned int incarnation{};
            name = "Horo qualification virtual device " + std::to_string(++incarnation);
            REQUIRE(SDL_InitSubSystem(SDL_INIT_GAMEPAD));
            SDL_VirtualJoystickDesc descriptor{};
            SDL_INIT_INTERFACE(&descriptor);
            descriptor.type = canonical ? SDL_JOYSTICK_TYPE_GAMEPAD : SDL_JOYSTICK_TYPE_UNKNOWN;
            descriptor.naxes = SDL_GAMEPAD_AXIS_COUNT;
            descriptor.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
            descriptor.button_mask = (1U << SDL_GAMEPAD_BUTTON_SOUTH);
            descriptor.axis_mask = (1U << SDL_GAMEPAD_AXIS_LEFTX);
            descriptor.name = name.c_str();
            descriptor.userdata = this;
            if (rumble)
                descriptor.Rumble = [](void *userdata, Uint16 low, Uint16 high) {
                    auto &pad = *static_cast<NativeVirtualPad *>(userdata);
                    pad.low = low;
                    pad.high = high;
                    return true;
                };
            native = SDL_AttachVirtualJoystick(&descriptor);
            REQUIRE(native != 0);
            joystick = SDL_OpenJoystick(native);
            REQUIRE(joystick != nullptr);
        }

        ~NativeVirtualPad() {
            SDL_CloseJoystick(joystick);
            (void)SDL_DetachVirtualJoystick(native);
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        }

        NativeVirtualPad(const NativeVirtualPad &) = delete;
        NativeVirtualPad &operator=(const NativeVirtualPad &) = delete;
    };

    TEST_CASE("SDL virtual gamepad routes native events and cancels rumble on focus loss", "[unit][input][sdl][gamepad]") {
        NativeVirtualPad native{true};
        SdlInputBackend backend;
        Horo::Tests::BindFocusedSdlTestWindow(backend, 7);
        backend.BeginFrame(1);
        backend.PollEvents();
        const auto &first = backend.Commit();
        const auto found = std::ranges::find(first.gamepads, native.name, &GamepadState::name);
        REQUIRE(found != first.gamepads.end());
        REQUIRE(found->canonicalMapping);
        const auto id = found->id;

        backend.BeginFrame(2);
        REQUIRE(SDL_SetJoystickVirtualButton(native.joystick, SDL_GAMEPAD_BUTTON_SOUTH, true));
        REQUIRE(SDL_SetJoystickVirtualAxis(native.joystick, SDL_GAMEPAD_AXIS_LEFTX, 24575));
        SDL_UpdateJoysticks();
        backend.PollEvents();
        InputRouter router;
        const InputContextId contextId{"gameplay"};
        REQUIRE(router
                    .SetActionMap(
                        {{ActionId{"jump"}, ActionValueType::Digital, contextId, true, {{.kind = BindingControlKind::GamepadButton}}}})
                    .HasValue());
        auto context = router.PushContext(contextId, InputContextKind::Gameplay);
        router.BeginFrame(backend.Commit());
        REQUIRE(router.AssignGamepad(0, id));
        REQUIRE(router.ReadAction(context, ActionId{"jump"}, 0).pressed);
        REQUIRE(router.Snapshot().FindGamepad(id)->axes[0] > 0.7F);
        REQUIRE(backend.PlayRumble(id, {.lowFrequency = 0.5F, .highFrequency = 0.25F, .durationMilliseconds = 1000}).HasValue());
        REQUIRE(native.low != 0);
        REQUIRE(backend.PlayRumble(id, {.lowFrequency = std::numeric_limits<float>::quiet_NaN()}).HasError());

        backend.BeginFrame(3);
        SDL_Event focus{};
        focus.type = SDL_EVENT_WINDOW_FOCUS_LOST;
        focus.window.windowID = 7;
        backend.ProcessEvent(focus);
        router.BeginFrame(backend.Commit());
        REQUIRE(native.low == 0);
        REQUIRE(native.high == 0);
        REQUIRE_FALSE(router.ReadAction(context, ActionId{"jump"}, 0).down);
        REQUIRE(backend.PlayRumble(id, {.lowFrequency = 0.5F, .durationMilliseconds = 1000}).HasError());
    }

    TEST_CASE("SDL device removal retires vibration and controls before a slot can be reused", "[unit][input][sdl][gamepad]") {
        NativeVirtualPad native{true};
        SdlInputBackend backend;
        Horo::Tests::BindFocusedSdlTestWindow(backend, 7);
        backend.BeginFrame(1);
        backend.PollEvents();
        const auto &opening = backend.Commit();
        const auto found = std::ranges::find(opening.gamepads, native.name, &GamepadState::name);
        REQUIRE(found != opening.gamepads.end());
        auto active = found->id;

        const auto firstRemoval = GENERATE(SDL_EVENT_GAMEPAD_REMOVED, SDL_EVENT_JOYSTICK_REMOVED);
        for (unsigned cycle = 0; cycle < 3; ++cycle) {
            backend.BeginFrame(2 + cycle);
            SDL_Event press{};
            press.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
            press.gbutton.which = native.native;
            press.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
            press.gbutton.down = true;
            backend.ProcessEvent(press);
            REQUIRE(backend.PlayRumble(active, {.lowFrequency = 0.5F, .durationMilliseconds = 1000}).HasValue());
            REQUIRE(native.low != 0);

            // Keep the virtual joystick attached so retirement must explicitly stop its effect.
            SDL_Event removed{};
            removed.type = firstRemoval;
            if (firstRemoval == SDL_EVENT_GAMEPAD_REMOVED)
                removed.gdevice.which = native.native;
            else
                removed.jdevice.which = native.native;
            backend.ProcessEvent(removed);
            backend.ProcessEvent(removed);
            CHECK(native.low == 0);
            CHECK(backend.PlayRumble(active, {}).HasError());

            SDL_Event added{};
            added.type = SDL_EVENT_GAMEPAD_ADDED;
            added.gdevice.which = native.native;
            backend.ProcessEvent(added);
            const auto &reopened = backend.Commit();
            const auto next = std::ranges::find(reopened.gamepads, native.name, &GamepadState::name);
            REQUIRE(next != reopened.gamepads.end());
            CHECK(next->id.slot == active.slot);
            CHECK(reopened.FindGamepad(active) == nullptr);
            CHECK_FALSE(next->buttons[static_cast<std::size_t>(GamepadButton::South)].down);
            active = next->id;
        }
    }

    TEST_CASE("Unknown SDL joystick remains usable without optional mapping or glyph packages", "[unit][input][sdl][gamepad]") {
        NativeVirtualPad native{false, false};
        SdlInputBackend backend;
        backend.BeginFrame(1);
        backend.PollEvents();
        const auto &first = backend.Commit();
        const auto found = std::ranges::find(first.gamepads, native.name, &GamepadState::name);
        REQUIRE(found != first.gamepads.end());
        REQUIRE_FALSE(found->canonicalMapping);
        const auto id = found->id;
        backend.BeginFrame(2);
        SDL_Event event{};
        event.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        event.gbutton.which = native.native;
        event.gbutton.button = SDL_GAMEPAD_BUTTON_SOUTH;
        event.gbutton.down = true;
        backend.ProcessEvent(event);
        event = {};
        event.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
        event.gaxis.which = native.native;
        event.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTX;
        event.gaxis.value = 24575;
        backend.ProcessEvent(event);
        event = {};
        event.type = SDL_EVENT_GAMEPAD_REMOVED;
        event.gdevice.which = native.native;
        backend.ProcessEvent(event);

        REQUIRE(SDL_SetJoystickVirtualButton(native.joystick, 0, true));
        SDL_UpdateJoysticks();
        backend.PollEvents();
        InputRouter router;
        const InputContextId contextId{"menu"};
        REQUIRE(router
                    .SetActionMap({{ActionId{"confirm"},
                                    ActionValueType::Digital,
                                    contextId,
                                    true,
                                    {{.kind = BindingControlKind::RawGamepadButton, .rawControl = 0}}}})
                    .HasValue());
        auto context = router.PushContext(contextId, InputContextKind::FocusedGuiWidget);
        router.BeginFrame(backend.Commit());
        const auto *raw = router.Snapshot().FindGamepad(id);
        REQUIRE(raw != nullptr);
        CHECK_FALSE(raw->buttons[static_cast<std::size_t>(GamepadButton::South)].down);
        CHECK(raw->axes[static_cast<std::size_t>(GamepadAxis::LeftX)] == 0.0F);
        REQUIRE(router.AssignGamepad(1, id));
        REQUIRE(router.ReadAction(context, ActionId{"confirm"}, 1).pressed);
        REQUIRE(backend.PlayRumble(id, {.lowFrequency = 0.5F, .durationMilliseconds = 1000}).HasError());
        REQUIRE(CanonicalGlyph({BindingControlKind::RawGamepadButton, 0}).label == "Raw button 0");
    }

    TEST_CASE("Replacing the SDL collector rediscovers attached controllers after add events drain", "[unit][input][sdl][gamepad]") {
        const bool canonical = GENERATE(true, false);
        NativeVirtualPad native{canonical, false};
        const auto findNative = [&native](const RawInputSnapshot &snapshot) {
            return std::ranges::find(snapshot.gamepads, native.name, &GamepadState::name);
        };
        const auto button = [canonical](const GamepadState &pad) -> const ButtonState & {
            return canonical ? pad.buttons[static_cast<std::size_t>(GamepadButton::South)] : pad.rawButtons.at(0);
        };
        GamepadDeviceId retired;
        {
            SdlInputBackend first;
            first.BeginFrame(1);
            first.PollEvents();
            const auto &snapshot = first.Commit();
            const auto found = findNative(snapshot);
            REQUIRE(found != snapshot.gamepads.end());
            retired = found->id;
            first.BeginFrame(2);
            REQUIRE(SDL_SetJoystickVirtualButton(native.joystick, 0, true));
            SDL_UpdateJoysticks();
            first.PollEvents();
            const auto *pressed = first.Commit().FindGamepad(retired);
            REQUIRE(pressed != nullptr);
            REQUIRE(button(*pressed).down);
        }

        SdlInputBackend replacement;
        replacement.BeginFrame(3);
        const auto &snapshot = replacement.Commit();
        const auto found = findNative(snapshot);
        REQUIRE(found != snapshot.gamepads.end());
        CHECK(found->canonicalMapping == canonical);
        CHECK(found->id != retired);
        CHECK_FALSE(button(*found).down);
        CHECK(snapshot.FindGamepad(retired) == nullptr);
        CHECK(replacement.PlayRumble(retired, {}).HasError());
        const auto fresh = found->id;

        replacement.BeginFrame(4);
        REQUIRE(SDL_SetJoystickVirtualButton(native.joystick, 0, false));
        SDL_UpdateJoysticks();
        REQUIRE(SDL_SetJoystickVirtualButton(native.joystick, 0, true));
        SDL_UpdateJoysticks();
        replacement.PollEvents();
        const auto &updated = replacement.Commit();
        const auto *pad = updated.FindGamepad(fresh);
        REQUIRE(pad != nullptr);
        REQUIRE(std::ranges::count(updated.gamepads, native.name, &GamepadState::name) == 1);
        CHECK(button(*pad).pressed);
    }

    TEST_CASE("SDL discovery waits for gamepad subsystem startup", "[unit][input][sdl][gamepad]") {
        const bool canonical = GENERATE(true, false);
        std::optional<NativeVirtualPad> native;
        SdlInputBackend backend;
        REQUIRE(SDL_WasInit(SDL_INIT_GAMEPAD) == 0);
        backend.BeginFrame(1);
        REQUIRE(backend.Commit().gamepads.empty());

        native.emplace(canonical, false);
        SDL_PumpEvents();
        SDL_FlushEvents(SDL_EVENT_JOYSTICK_ADDED, SDL_EVENT_JOYSTICK_ADDED);
        SDL_FlushEvents(SDL_EVENT_GAMEPAD_ADDED, SDL_EVENT_GAMEPAD_ADDED);
        backend.BeginFrame(2);
        const auto &snapshot = backend.Commit();
        const auto found = std::ranges::find(snapshot.gamepads, native->name, &GamepadState::name);
        REQUIRE(found != snapshot.gamepads.end());
        CHECK(found->id.IsValid());
        CHECK(found->canonicalMapping == canonical);
    }

    TEST_CASE("Optional SDL mapping upgrades a raw device through a fresh canonical generation", "[unit][input][sdl][gamepad]") {
        NativeVirtualPad native{false, false};
        SdlInputBackend backend;
        backend.BeginFrame(1);
        backend.PollEvents();
        const auto &first = backend.Commit();
        const auto found = std::ranges::find(first.gamepads, native.name, &GamepadState::name);
        REQUIRE(found != first.gamepads.end());
        REQUIRE_FALSE(found->canonicalMapping);
        const auto old = found->id;
        REQUIRE(backend.InstallGamepadMapping("bad").HasError());
        std::array<char, 33> guid{};
        SDL_GUIDToString(SDL_GetJoystickGUID(native.joystick), guid.data(), static_cast<int>(guid.size()));
        const std::string mapping = std::string{guid.data()} + ",Horo mapped device,a:b0,leftx:a0,";
        REQUIRE(backend.InstallGamepadMapping(mapping).HasValue());
        SECTION("the owner receives SDL mapping events") {}
        SECTION("another consumer already drained the mapping events") {
            SDL_PumpEvents();
            SDL_FlushEvent(SDL_EVENT_GAMEPAD_ADDED);
            SDL_FlushEvent(SDL_EVENT_GAMEPAD_REMAPPED);
        }
        backend.BeginFrame(2);
        backend.PollEvents();
        const auto &mapped = backend.Commit();
        REQUIRE(mapped.FindGamepad(old) == nullptr);
        const auto replacement = std::ranges::find_if(mapped.gamepads, [old](const GamepadState &pad) {
            return pad.id.slot == old.slot;
        });
        REQUIRE(replacement != mapped.gamepads.end());
        REQUIRE(replacement->canonicalMapping);
        REQUIRE(replacement->id != old);
        REQUIRE(backend.PlayRumble(old, {}).HasError());
    }
}  // namespace
