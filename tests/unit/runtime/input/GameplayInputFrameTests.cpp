#include "Horo/Runtime/Input.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

namespace {
    using namespace Horo::Input;

    InputBinding KeyBinding(const Key key, const float scale = 1.0F, const std::uint8_t component = 0) {
        return InputBinding{.kind = BindingControlKind::Key, .key = key, .scale = scale, .component = component};
    }

    TEST_CASE("Pointer interruption withdraws only pending pointer commands before the next tick",
              "[unit][runtime][input][accessibility]") {
        const bool repeat = GENERATE(false, true);
        const bool keyboardJump = GENERATE(false, true);
        const bool disconnect = GENERATE(false, true);
        CAPTURE(repeat, keyboardJump, disconnect);
        InputService input;
        const InputContextId play{"play"};
        InputBinding pointer{.kind = BindingControlKind::PointerButton, .pointerButton = PointerButton::Primary};
        pointer.accessibility.digital = {.repeat = true, .repeatDelayMicroseconds = 50, .repeatIntervalMicroseconds = 20};
        const InputBinding wheel{.kind = BindingControlKind::PointerWheelY};
        REQUIRE(input.Router()
                    .SetActionMap({{ActionId{"move"}, ActionValueType::Axis2D, play, true, {wheel}},
                                   {ActionId{"jump"}, ActionValueType::Digital, play, true, {pointer, KeyBinding(Key::J)}},
                                   {ActionId{"interact"}, ActionValueType::Digital, play, true, {KeyBinding(Key::K)}}})
                    .HasValue());
        auto context = input.Router().PushContext(play, InputContextKind::Gameplay);
        GameplayInputFrameBuilder builder{ActionId{"move"}, ActionId{"look"}, ActionId{"jump"}, ActionId{"interact"}};
        const auto capture = [&] {
            static_cast<void>(input.CommitFrame());
            builder.Capture(input.Router(), context);
            REQUIRE(builder.LastCaptureStatus() == ActionReadStatus::Resolved);
            input.Router().EndFrame();
        };
        input.BeginFrame(1, InputSampleTime{0});
        capture();
        if (repeat) {
            input.BeginFrame(2, InputSampleTime{10});
            input.Collector().SetPointerButton(PointerButton::Primary, true);
            capture();
            REQUIRE(builder.Consume(1).jumpPressed);
        }
        input.BeginFrame(3, InputSampleTime{60});
        input.Collector().SetPointerButton(PointerButton::Primary, true);
        input.Collector().AddPointerWheel(0.0F, 1.0F);
        input.Collector().SetKey(Key::J, keyboardJump);
        input.Collector().SetKey(Key::K, true);
        capture();  // No fixed tick before the next sample.
        input.BeginFrame(4, InputSampleTime{61});
        if (disconnect) {
            input.Collector().SetWindowState({.pointerDeviceAvailable = false});
            input.Collector().SetWindowState({.pointerDeviceAvailable = true});
        }
        input.Collector().SetPointerButton(PointerButton::Primary, false);
        input.Collector().SetKey(Key::J, false);
        input.Collector().SetKey(Key::K, false);
        capture();
        const auto frame = builder.Consume(2);
        CHECK(frame.jumpPressed == (keyboardJump || !disconnect));
        CHECK(frame.movePressed == !disconnect);
        CHECK(frame.interactPressed);
        CHECK(builder.Consume(3) == GameplayInputFrame{.tick = 3});
    }

    TEST_CASE("Pending sticky holds cannot cross a temporary reassignment before the next tick",
              "[unit][runtime][input][accessibility][assignment]") {
        const bool keyboard = GENERATE(false, true);
        CAPTURE(keyboard);
        InputService input;
        auto &router = input.Router();
        VirtualGamepad pad{input.Collector()}, peer{input.Collector()};
        const InputContextId play{"play"};
        const ActionId jump{"jump"};
        InputBinding binding = keyboard ? KeyBinding(Key::K) : InputBinding{.kind = BindingControlKind::GamepadButton};
        binding.requiredModifiers.control = true;
        binding.accessibility = {.digital = {.holdMicroseconds = 10}, .stickyModifiers = true};
        REQUIRE(router.SetActionMap({{jump, ActionValueType::Digital, play, true, {binding}}}).HasValue());
        auto context = router.PushContext(play, InputContextKind::Gameplay);
        GameplayInputFrameBuilder builder{{}, {}, jump, {}};
        input.BeginFrame(1, InputSampleTime{0});
        const auto device = pad.Connect();
        const auto other = peer.Connect();
        static_cast<void>(input.CommitFrame());
        REQUIRE(router.AssignGamepad(0, device));
        REQUIRE(router.AssignGamepad(1, other));
        const auto sample = [&](const FrameNumber frame, const bool control, const bool down) {
            input.BeginFrame(frame, InputSampleTime{frame * 10});
            input.Collector().SetModifiers({.control = control});
            if (keyboard)
                input.Collector().SetKey(Key::K, down);
            else
                REQUIRE((down ? pad.Press(GamepadButton::South) : pad.Release(GamepadButton::South)));
            static_cast<void>(input.CommitFrame());
            builder.Capture(router, context, 0);
            REQUIRE(builder.LastCaptureStatus() == ActionReadStatus::Resolved);
            router.EndFrame();
        };
        sample(2, false, false);
        sample(3, true, false);
        sample(4, false, true);
        CHECK_FALSE(builder.Consume(1).jumpPressed);
        sample(5, false, true);  // Hold threshold reached, no fixed tick yet.
        bool retained = false;
        SECTION("Ownership moves away and back") {
            if (keyboard) {
                router.AssignKeyboardMouse(2);
                router.AssignKeyboardMouse(0);
            } else {
                REQUIRE(router.AssignGamepad(2, device));
                REQUIRE(router.AssignGamepad(0, device));
            }
        }
        SECTION("Ownership is temporarily removed") {
            if (keyboard) {
                router.AssignKeyboardMouse(std::nullopt);
                router.AssignKeyboardMouse(0);
            } else {
                router.UnassignGamepad(device);
                REQUIRE(router.AssignGamepad(0, device));
            }
        }
        SECTION("Other players exchange a device") {
            REQUIRE(router.AssignGamepad(2, other));
            retained = true;
        }
        SECTION("The host confirms unchanged assignments") {
            REQUIRE(router.AssignGamepad(0, device));
            router.AssignKeyboardMouse(0);
            retained = true;
        }
        sample(6, false, false);
        CHECK(builder.Consume(2).jumpPressed == retained);
        CHECK_FALSE(builder.Consume(3).jumpPressed);
    }

    TEST_CASE("Assigned gyro look rates reach fixed tick commands and recording without presentation integration",
              "[unit][runtime][input][gyroscope]") {
        RawInputCollector collector;
        InputRouter router;
        const ActionId look{"look"};
        const InputContextId play{"play"};
        const InputBinding yaw{.kind = BindingControlKind::GyroscopeAxis, .gyroscope = {SensorAxis::Y, 2, GyroscopeSource::Gamepad}};
        const InputBinding pitch{.kind = BindingControlKind::GyroscopeAxis,
                                 .scale = -1,
                                 .component = 1,
                                 .gyroscope = {SensorAxis::X, 4, GyroscopeSource::Gamepad}};
        REQUIRE(router.SetActionMap({{look, ActionValueType::Axis2D, play, true, {yaw, pitch}}}).HasValue());
        auto context = router.PushContext(play, InputContextKind::Gameplay);
        collector.BeginFrame(900);
        VirtualGamepad controller{collector};
        const auto id = controller.Connect();
        REQUIRE(controller.SetGyroscopeSample({SensorAvailability::Available, {1, 1, 0}, 0, 1}));
        router.BeginFrame(collector.Commit());
        REQUIRE(router.AssignGamepad(0, id));
        GameplayInputFrameBuilder builder{{}, look, {}, {}};
        builder.Capture(router, context, 0);
        builder.Capture(router, context, 0);
        const auto first = builder.Consume(10), catchUp = builder.Consume(11);
        CHECK(first.lookX == 0.5F);
        CHECK(first.lookY == -0.25F);
        CHECK(catchUp.lookX == first.lookX);
        CHECK(catchUp.lookY == first.lookY);
        GameplayInputRecording recording;
        recording.Record(first);
        recording.Record(catchUp);
        CHECK(recording.Next() == first);
        CHECK(recording.Next() == catchUp);
        collector.BeginFrame(901);
        REQUIRE(controller.SetGyroscopeSample({.availability = SensorAvailability::Disabled}));
        router.BeginFrame(collector.Commit());
        builder.Capture(router, context, 0);
        const auto stopped = builder.Consume(12);
        CHECK(stopped.lookX == 0);
        CHECK(stopped.lookY == 0);
        CHECK(builder.LastCaptureStatus() == ActionReadStatus::Resolved);
    }

    std::array<GameplayInputFrame, 3> ProduceCadence(const bool catchUp) {
        RawInputCollector collector;
        InputRouter router;
        const InputContextId gameplayId{"gameplay"};
        REQUIRE((router
                     .SetActionMap({
                         ActionDescriptor{ActionId{"move"}, ActionValueType::Axis2D, gameplayId, true, {KeyBinding(Key::W, 1.0F, 1)}},
                         ActionDescriptor{ActionId{"look"}, ActionValueType::Axis2D, gameplayId, false, {}},
                         ActionDescriptor{ActionId{"jump"}, ActionValueType::Digital, gameplayId, true, {KeyBinding(Key::Space)}},
                         ActionDescriptor{ActionId{"interact"}, ActionValueType::Digital, gameplayId, false, {}},
                     })
                     .HasValue()));
        auto gameplay = router.PushContext(gameplayId, InputContextKind::Gameplay);
        GameplayInputFrameBuilder builder{ActionId{"move"}, ActionId{"look"}, ActionId{"jump"}, ActionId{"interact"}};
        std::array<GameplayInputFrame, 3> commands{};

        collector.BeginFrame(1);
        collector.SetKey(Key::W, true);
        collector.SetKey(Key::Space, true);
        router.BeginFrame(collector.Commit());
        builder.Capture(router, gameplay);
        builder.Capture(router, gameplay);  // One committed snapshot cannot duplicate an edge.
        if (!catchUp)
            commands[0] = builder.Consume(40);

        collector.BeginFrame(2);
        router.BeginFrame(collector.Commit());
        builder.Capture(router, gameplay);
        if (catchUp)
            commands[0] = builder.Consume(40);
        commands[1] = builder.Consume(41);

        collector.BeginFrame(3);
        collector.SetKey(Key::W, false);
        collector.SetKey(Key::Space, false);
        router.BeginFrame(collector.Commit());
        builder.Capture(router, gameplay);
        commands[2] = builder.Consume(42);
        return commands;
    }

    TEST_CASE("Gameplay Commands Survive Zero Tick Frames And Match Different Presentation Cadences", "[unit][runtime][input]") {
        const auto steady = ProduceCadence(false);
        const auto catchUp = ProduceCadence(true);
        REQUIRE((steady == catchUp));
        REQUIRE((steady[0].tick == 40 && steady[0].moveY == 1.0F && steady[0].jumpPressed));
        REQUIRE((steady[0].moveDown && steady[0].movePressed && !steady[0].moveReleased));
        REQUIRE((steady[1].tick == 41 && steady[1].moveY == 1.0F && !steady[1].jumpPressed));
        REQUIRE((steady[1].moveDown && !steady[1].movePressed && !steady[1].moveReleased));
        REQUIRE((steady[2].tick == 42 && steady[2].moveY == 0.0F && !steady[2].jumpPressed));
        REQUIRE((!steady[2].moveDown && !steady[2].movePressed && steady[2].moveReleased));

        GameplayInputRecording recording;
        for (const GameplayInputFrame &command : steady)
            recording.Record(command);
        for (const GameplayInputFrame &command : steady)
            REQUIRE((recording.Next() == command));
        REQUIRE((!recording.Next().has_value()));
        recording.ResetReplay();
        for (const GameplayInputFrame &command : catchUp)
            REQUIRE((recording.Next() == command));
    }

    TEST_CASE("Replacing a player's gamepad retires its unconsumed tick commands", "[unit][runtime][input]") {
        InputService input;
        auto &router = input.Router();
        const InputContextId play{"play"};
        const InputBinding jump{.kind = BindingControlKind::GamepadButton, .gamepadButton = GamepadButton::South};
        REQUIRE(router.SetActionMap({{ActionId{"jump"}, ActionValueType::Digital, play, true, {jump}}}).HasValue());
        auto gameplay = router.PushContext(play, InputContextKind::Gameplay);
        GameplayInputFrameBuilder builder{{}, {}, ActionId{"jump"}, {}};
        GameplayInputFrameBuilder peerBuilder{{}, {}, ActionId{"jump"}, {}};
        VirtualGamepad gamepad{input.Collector()};
        VirtualGamepad peerGamepad{input.Collector()};

        input.BeginFrame(1);
        const auto retired = gamepad.Connect();
        const auto peer = peerGamepad.Connect();
        static_cast<void>(input.CommitFrame());
        REQUIRE(router.AssignGamepad(0, retired));
        REQUIRE(router.AssignGamepad(1, peer));
        builder.Capture(router, gameplay, 0);
        peerBuilder.Capture(router, gameplay, 1);

        input.BeginFrame(2);
        REQUIRE(gamepad.Press(GamepadButton::South));
        REQUIRE(peerGamepad.Press(GamepadButton::South));
        static_cast<void>(input.CommitFrame());
        builder.Capture(router, gameplay, 0);
        peerBuilder.Capture(router, gameplay, 1);

        input.BeginFrame(3);
        gamepad.Disconnect();
        const auto replacement = gamepad.Connect();
        REQUIRE(replacement != retired);
        static_cast<void>(input.CommitFrame());
        REQUIRE(router.AssignGamepad(0, replacement));
        builder.Capture(router, gameplay, 0);
        peerBuilder.Capture(router, gameplay, 1);
        CHECK(builder.Consume(41) == GameplayInputFrame{.tick = 41});
        CHECK(peerBuilder.Consume(41).jumpPressed);

        input.BeginFrame(4);
        REQUIRE(gamepad.Press(GamepadButton::South));
        static_cast<void>(input.CommitFrame());
        builder.Capture(router, gameplay, 0);
        peerBuilder.Capture(router, gameplay, 1);
        CHECK(builder.Consume(42).jumpPressed);
        CHECK(builder.Consume(43) == GameplayInputFrame{.tick = 43});
        CHECK(peerBuilder.Consume(42) == GameplayInputFrame{.tick = 42});
    }

    TEST_CASE("Retired gameplay routing cannot emit a queued keyboard command", "[unit][runtime][input]") {
        InputService input;
        auto &router = input.Router();
        const InputContextId play{"play"};
        const ActionId jump{"jump"};
        REQUIRE(router.SetActionMap({{jump, ActionValueType::Digital, play, true, {KeyBinding(Key::Space)}}}).HasValue());
        auto context = router.PushContext(play, InputContextKind::Gameplay);
        GameplayInputFrameBuilder builder{{}, {}, jump, {}};
        input.BeginFrame(1);
        input.Collector().SetKey(Key::Space, true);
        static_cast<void>(input.CommitFrame());
        builder.Capture(router, context, 0);

        Key currentBinding = Key::Space;
        SECTION("another context incarnation replaces the previous one") {
            context = {};
            context = router.PushContext(play, InputContextKind::Gameplay);
        }
        SECTION("the action map replaces the binding") {
            currentBinding = Key::K;
            REQUIRE(router.SetActionMap({{jump, ActionValueType::Digital, play, true, {KeyBinding(currentBinding)}}}).HasValue());
        }
        SECTION("keyboard and mouse move to another player") {
            router.AssignKeyboardMouse(1);
        }
        input.BeginFrame(2);
        input.Collector().SetKey(Key::Space, false);
        static_cast<void>(input.CommitFrame());
        builder.Capture(router, context, 0);
        CHECK(builder.Consume(9) == GameplayInputFrame{.tick = 9});

        router.AssignKeyboardMouse(0);
        input.BeginFrame(3);
        input.Collector().SetKey(currentBinding, true);
        static_cast<void>(input.CommitFrame());
        builder.Capture(router, context, 0);
        CHECK(builder.Consume(10).jumpPressed);
        CHECK(builder.Consume(11) == GameplayInputFrame{.tick = 11});
    }

    TEST_CASE("Gameplay Repeat Commands Survive Zero Tick Frames And Fire Once", "[unit][runtime][input][accessibility]") {
        InputService input;
        const InputContextId gameplayId{"gameplay"};
        auto jumpBinding = KeyBinding(Key::Space);
        auto interactBinding = KeyBinding(Key::K);
        jumpBinding.accessibility.digital = {.repeat = true, .repeatDelayMicroseconds = 50, .repeatIntervalMicroseconds = 20};
        interactBinding.accessibility = jumpBinding.accessibility;
        REQUIRE(input.Router()
                    .SetActionMap({{ActionId{"jump"}, ActionValueType::Digital, gameplayId, true, {jumpBinding}},
                                   {ActionId{"interact"}, ActionValueType::Digital, gameplayId, true, {interactBinding}}})
                    .HasValue());
        auto gameplay = input.Router().PushContext(gameplayId, InputContextKind::Gameplay);
        GameplayInputFrameBuilder builder{ActionId{"move"}, ActionId{"look"}, ActionId{"jump"}, ActionId{"interact"}};
        FrameNumber frame{};
        const auto capture = [&](const std::uint64_t time, const bool down, const bool focused = true) {
            input.Router().EndFrame();
            input.BeginFrame(++frame, InputSampleTime{time});
            input.Collector().SetKey(Key::Space, down);
            input.Collector().SetKey(Key::K, down);
            input.Collector().SetWindowState({.focused = focused});
            static_cast<void>(input.CommitFrame());
            builder.Capture(input.Router(), gameplay);
        };
        capture(0, false);
        capture(10, true);
        const auto activation = builder.Consume(1);
        REQUIRE(activation.jumpPressed);
        REQUIRE(activation.interactPressed);
        REQUIRE(builder.Consume(2) == GameplayInputFrame{.tick = 2});

        capture(60, true);  // Repeat, followed by a presentation frame without a repeat.
        builder.Capture(input.Router(), gameplay);
        capture(61, true);
        const auto repeat = builder.Consume(3);
        REQUIRE(repeat.jumpPressed);
        REQUIRE(repeat.interactPressed);
        REQUIRE(builder.Consume(4) == GameplayInputFrame{.tick = 4});

        capture(80, true);
        capture(100, true);  // Two repeats coalesce before the next fixed tick.
        REQUIRE(builder.Consume(5).jumpPressed);
        REQUIRE(builder.Consume(6) == GameplayInputFrame{.tick = 6});
        capture(120, true);
        capture(121, true, false);  // Losing ownership clears an unconsumed repeat.
        REQUIRE(builder.Consume(7) == GameplayInputFrame{.tick = 7});
        capture(130, false);
        capture(140, true);
        builder.Reset();
        REQUIRE(builder.Consume(8) == GameplayInputFrame{.tick = 8});
    }

    TEST_CASE("Reversed input time withdraws queued repeats while admitting new gameplay edges", "[unit][runtime][input][accessibility]") {
        InputService input;
        const InputContextId play{"play"};
        auto jump = KeyBinding(Key::Space);
        jump.accessibility.digital = {.repeat = true, .repeatDelayMicroseconds = 10};
        REQUIRE(input.Router()
                    .SetActionMap({{ActionId{"jump"}, ActionValueType::Digital, play, true, {jump}},
                                   {ActionId{"interact"}, ActionValueType::Digital, play, true, {KeyBinding(Key::K)}}})
                    .HasValue());
        auto gameplay = input.Router().PushContext(play, InputContextKind::Gameplay);
        GameplayInputFrameBuilder builder{{}, {}, ActionId{"jump"}, ActionId{"interact"}};
        FrameNumber frame{};
        const auto capture = [&](const std::uint64_t time, const bool held, const bool interact) {
            input.BeginFrame(++frame, InputSampleTime{time});
            input.Collector().SetKey(Key::Space, held);
            input.Collector().SetKey(Key::K, interact);
            static_cast<void>(input.CommitFrame());
            builder.Capture(input.Router(), gameplay);
        };
        capture(0, false, false);
        capture(1, true, false);
        REQUIRE(builder.Consume(1).jumpPressed);
        capture(11, true, false);  // No fixed tick consumes this repeat.
        const bool reversed = GENERATE(false, true);
        CAPTURE(reversed);
        const std::uint64_t time = reversed ? 2 : 11;
        capture(time, true, true);
        GameplayInputRecording recording;
        recording.Record(builder.Consume(2));
        recording.Record(builder.Consume(3));
        capture(time + 1, false, false);
        capture(time + 2, true, false);
        recording.Record(builder.Consume(4));
        CHECK(recording.Next() == GameplayInputFrame{.tick = 2, .jumpPressed = !reversed, .interactPressed = true});
        CHECK(recording.Next() == GameplayInputFrame{.tick = 3});
        CHECK(recording.Next() == GameplayInputFrame{.tick = 4, .jumpPressed = true});
    }

    TEST_CASE("Accessible remapping fences pending tick commands and preserves deterministic replay",
              "[unit][runtime][input][accessibility][rebinding][replay]") {
        InputService input;
        auto &router = input.Router();
        const InputContextId play{"play"};
        const ActionId jump{"jump"};
        auto original = KeyBinding(Key::Space);
        original.accessibility.digital.toggle = true;
        REQUIRE(router.SetActionMap({{jump, ActionValueType::Digital, play, true, {original}}}).HasValue());
        auto context = router.PushContext(play, InputContextKind::Gameplay);
        GameplayInputFrameBuilder builder{{}, {}, jump, {}};
        VirtualGamepad pad{input.Collector()};
        input.BeginFrame(1, InputSampleTime{0});
        const auto device = pad.Connect();
        static_cast<void>(input.CommitFrame());
        REQUIRE(router.AssignGamepad(0, device));
        builder.Capture(router, context, 0);
        const auto capture = [&](FrameNumber frame, std::uint64_t time, bool key, bool button) {
            router.EndFrame();
            input.BeginFrame(frame, InputSampleTime{time});
            input.Collector().SetKey(Key::Space, key);
            REQUIRE((button ? pad.Press(GamepadButton::South) : pad.Release(GamepadButton::South)));
            static_cast<void>(input.CommitFrame());
            builder.Capture(router, context, 0);
            REQUIRE(builder.LastCaptureStatus() == ActionReadStatus::Resolved);
        };
        capture(2, 10, true, false);  // Queue a toggle with no fixed tick yet.
        InputBinding replacement{.kind = BindingControlKind::GamepadButton, .gamepadButton = GamepadButton::South};
        replacement.accessibility.digital.holdMicroseconds = 50;
        bool retained{};
        SECTION("Rejected profile retains the pending keyboard edge") {
            REQUIRE(router.SetProfile({.overrides = {{jump, {replacement, replacement}}}}).HasError());
            retained = true;
        }
        SECTION("Applied profile retires the pending keyboard edge") {
            REQUIRE(router.SetProfile({.overrides = {{jump, {replacement}}}}).HasValue());
        }
        capture(3, 20, false, false);
        GameplayInputRecording recording;
        recording.Record(builder.Consume(100));
        if (retained)
            REQUIRE(router.SetProfile({.overrides = {{jump, {replacement}}}}).HasValue());
        // The retiring toggle delivers its release before the replacement can observe neutral input.
        capture(4, 25, false, false);
        capture(5, 30, false, false);
        capture(6, 40, false, true);
        capture(7, 89, false, true);
        recording.Record(builder.Consume(101));
        capture(8, 90, false, true);
        capture(9, 91, false, true);
        recording.Record(builder.Consume(102));
        recording.Record(builder.Consume(103));
        for (int pass = 0; pass < 2; ++pass) {
            recording.ResetReplay();
            CHECK(recording.Next() == GameplayInputFrame{.tick = 100, .jumpPressed = retained});
            CHECK(recording.Next() == GameplayInputFrame{.tick = 101});
            CHECK(recording.Next() == GameplayInputFrame{.tick = 102, .jumpPressed = true});
            CHECK(recording.Next() == GameplayInputFrame{.tick = 103});
            CHECK_FALSE(recording.Next());
        }
    }

    TEST_CASE("Gameplay Capture Preserves Clock Failures And Clears Previously Latched Commands", "[unit][runtime][input][accessibility]") {
        InputService input;
        const InputContextId gameplayId{"gameplay"};
        auto jumpBinding = KeyBinding(Key::Space);
        jumpBinding.accessibility.digital.holdMicroseconds = 10;
        REQUIRE(input.Router()
                    .SetActionMap({{ActionId{"move"}, ActionValueType::Axis2D, gameplayId, true, {KeyBinding(Key::W, 1.0F, 1)}},
                                   {ActionId{"jump"}, ActionValueType::Digital, gameplayId, true, {jumpBinding}},
                                   {ActionId{"interact"}, ActionValueType::Digital, gameplayId, true, {KeyBinding(Key::K)}}})
                    .HasValue());
        auto gameplay = input.Router().PushContext(gameplayId, InputContextKind::Gameplay);
        GameplayInputFrameBuilder builder{ActionId{"move"}, ActionId{"look"}, ActionId{"jump"}, ActionId{"interact"}};
        REQUIRE(builder.LastCaptureStatus() == ActionReadStatus::Unavailable);
        FrameNumber frame{};
        const auto capture = [&](const std::optional<InputSampleTime> time, const bool down) {
            input.BeginFrame(++frame, time);
            input.Collector().SetKey(Key::W, down);
            input.Collector().SetKey(Key::Space, down);
            input.Collector().SetKey(Key::K, down);
            static_cast<void>(input.CommitFrame());
            builder.Capture(input.Router(), gameplay);
        };
        capture(InputSampleTime{0}, false);
        capture(InputSampleTime{1}, true);
        capture(InputSampleTime{11}, true);  // Movement and two commands are pending without a fixed tick.
        REQUIRE(builder.LastCaptureStatus() == ActionReadStatus::Resolved);
        capture(std::nullopt, true);
        REQUIRE(builder.LastCaptureStatus() == ActionReadStatus::ClockUnavailable);
        builder.Capture(input.Router(), gameplay);
        REQUIRE(builder.LastCaptureStatus() == ActionReadStatus::ClockUnavailable);
        REQUIRE(builder.Consume(1) == GameplayInputFrame{.tick = 1});

        capture(InputSampleTime{20}, true);
        REQUIRE(builder.LastCaptureStatus() == ActionReadStatus::Resolved);
        const auto restored = builder.Consume(2);
        REQUIRE(restored.moveY == 1.0F);
        REQUIRE_FALSE(restored.jumpPressed);
        REQUIRE_FALSE(restored.interactPressed);
        capture(InputSampleTime{21}, false);
        capture(InputSampleTime{22}, true);
        const auto fresh = builder.Consume(3);
        REQUIRE_FALSE(fresh.jumpPressed);
        REQUIRE(fresh.interactPressed);
        capture(InputSampleTime{32}, true);
        REQUIRE(builder.Consume(4).jumpPressed);
        builder.Reset();
        REQUIRE(builder.LastCaptureStatus() == ActionReadStatus::Unavailable);
        REQUIRE(builder.Consume(5) == GameplayInputFrame{.tick = 5});
    }

    TEST_CASE("Gameplay Capture Neutralizes Pending Commands When Ownership Changes", "[unit][runtime][input]") {
        RawInputCollector collector;
        InputRouter router;
        const InputContextId gameplayId{"gameplay"};
        REQUIRE((
            router
                .SetActionMap({ActionDescriptor{ActionId{"move"}, ActionValueType::Axis2D, gameplayId, true, {KeyBinding(Key::W, 1.0F, 1)}},
                               ActionDescriptor{ActionId{"jump"}, ActionValueType::Digital, gameplayId, true, {KeyBinding(Key::Space)}}})
                .HasValue()));
        auto gameplay = router.PushContext(gameplayId, InputContextKind::Gameplay);
        GameplayInputFrameBuilder builder{ActionId{"move"}, ActionId{"look"}, ActionId{"jump"}, ActionId{"interact"}};
        collector.BeginFrame(1);
        collector.SetKey(Key::W, true);
        collector.SetKey(Key::Space, true);
        router.BeginFrame(collector.Commit());
        builder.Capture(router, gameplay);  // No simulation tick yet.

        collector.BeginFrame(2);
        router.BeginFrame(collector.Commit());
        auto modal = router.PushContext(InputContextId{"modal"}, InputContextKind::ModalRoot);
        builder.Capture(router, gameplay);
        REQUIRE((builder.Consume(1) == GameplayInputFrame{.tick = 1}));

        modal.Reset();
        collector.BeginFrame(3);
        router.BeginFrame(collector.Commit());
        builder.Capture(router, gameplay);
        REQUIRE((builder.Consume(2).moveY == 1.0F));
        REQUIRE((!builder.Consume(3).jumpPressed));

        collector.BeginFrame(4);
        collector.SetWindowState({.focused = false});
        router.BeginFrame(collector.Commit());
        builder.Capture(router, gameplay);
        REQUIRE((builder.Consume(4) == GameplayInputFrame{.tick = 4}));
        builder.Reset();
        REQUIRE((builder.Consume(5) == GameplayInputFrame{.tick = 5}));
    }

    TEST_CASE("Same-frame focus recovery clears queued gameplay presses and repeats before catch-up",
              "[unit][runtime][input][accessibility]") {
        InputService input;
        auto &router = input.Router();
        const InputContextId play{"play"};
        auto interact = KeyBinding(Key::K);
        interact.accessibility.digital = {.repeat = true, .repeatDelayMicroseconds = 10};
        REQUIRE(router
                    .SetActionMap({{ActionId{"move"}, ActionValueType::Axis2D, play, true, {KeyBinding(Key::W, 1.0F, 1)}},
                                   {ActionId{"jump"}, ActionValueType::Digital, play, true, {KeyBinding(Key::Space)}},
                                   {ActionId{"interact"}, ActionValueType::Digital, play, true, {interact}}})
                    .HasValue());
        auto gameplay = router.PushContext(play, InputContextKind::Gameplay);
        GameplayInputFrameBuilder builder{ActionId{"move"}, {}, ActionId{"jump"}, ActionId{"interact"}};
        const auto capture = [&] {
            static_cast<void>(input.CommitFrame());
            builder.Capture(router, gameplay);
        };
        input.BeginFrame(0, InputSampleTime{0});
        capture();
        input.BeginFrame(1, InputSampleTime{0});
        input.Collector().SetKey(Key::K, true);
        capture();
        REQUIRE(builder.Consume(1).interactPressed);
        input.BeginFrame(2, InputSampleTime{10});
        input.Collector().SetKey(Key::W, true);
        input.Collector().SetKey(Key::Space, true);
        capture();  // No fixed tick consumes the movement, jump or interact repeat.
        input.BeginFrame(3, InputSampleTime{11});
        input.Collector().SetWindowState({.focused = false});
        input.Collector().SetWindowState({.focused = true});
        capture();
        builder.Capture(router, gameplay);
        CHECK(builder.LastCaptureStatus() == ActionReadStatus::Unavailable);
        GameplayInputRecording recording;
        recording.Record(builder.Consume(2));
        recording.Record(builder.Consume(3));
        input.BeginFrame(4, InputSampleTime{12});
        input.Collector().SetKey(Key::Space, true);
        capture();
        CHECK(builder.LastCaptureStatus() == ActionReadStatus::Resolved);
        recording.Record(builder.Consume(4));
        recording.Record(builder.Consume(5));
        CHECK(recording.Next() == GameplayInputFrame{.tick = 2});
        CHECK(recording.Next() == GameplayInputFrame{.tick = 3});
        CHECK(recording.Next() == GameplayInputFrame{.tick = 4, .jumpPressed = true});
        CHECK(recording.Next() == GameplayInputFrame{.tick = 5});
    }

    TEST_CASE("Gameplay Capture Uses The Consumption Ledger Before Tick Production", "[unit][runtime][input]") {
        RawInputCollector collector;
        InputRouter router;
        const InputContextId gameplayId{"gameplay"};
        REQUIRE(
            (router.SetActionMap({ActionDescriptor{ActionId{"jump"}, ActionValueType::Digital, gameplayId, true, {KeyBinding(Key::Space)}}})
                 .HasValue()));
        auto gameplay = router.PushContext(gameplayId, InputContextKind::Gameplay);
        GameplayInputFrameBuilder builder{ActionId{"move"}, ActionId{"look"}, ActionId{"jump"}, ActionId{"interact"}};
        collector.BeginFrame(1);
        collector.SetKey(Key::Space, true);
        router.BeginFrame(collector.Commit());
        auto gui = router.PushContext(InputContextId{"gui"}, InputContextKind::FocusedGuiWidget);
        REQUIRE((router.ConsumeKey(gui, Key::Space)));
        gui.Reset();
        builder.Capture(router, gameplay);
        REQUIRE((!builder.Consume(1).jumpPressed));

        collector.BeginFrame(2);
        collector.SetKey(Key::Space, false);
        router.BeginFrame(collector.Commit());
        builder.Capture(router, gameplay);
        REQUIRE((!builder.Consume(2).jumpPressed));

        collector.BeginFrame(3);
        collector.SetKey(Key::Space, true);
        router.BeginFrame(collector.Commit());
        builder.Capture(router, gameplay);
        REQUIRE((builder.Consume(3).jumpPressed));
    }

    TEST_CASE("Tick Frames Preserve Move Action Edges When Opposing Axes Cancel", "[unit][runtime][input]") {
        RawInputCollector collector;
        InputRouter router;
        const InputContextId gameplayId{"gameplay"};
        REQUIRE((router
                     .SetActionMap({ActionDescriptor{ActionId{"move"},
                                                     ActionValueType::Axis2D,
                                                     gameplayId,
                                                     true,
                                                     {KeyBinding(Key::W, 1.0F, 1), KeyBinding(Key::S, -1.0F, 1)}}})
                     .HasValue()));
        auto gameplay = router.PushContext(gameplayId, InputContextKind::Gameplay);
        GameplayInputFrameBuilder builder{ActionId{"move"}, {}, {}, {}};

        collector.BeginFrame(1);
        collector.SetKey(Key::W, true);
        router.BeginFrame(collector.Commit());
        builder.Capture(router, gameplay);
        const GameplayInputFrame first = builder.Consume(1);
        REQUIRE((first.moveY == 1.0F && first.moveDown && first.movePressed && !first.moveReleased));

        collector.BeginFrame(2);
        collector.SetKey(Key::S, true);
        router.BeginFrame(collector.Commit());
        builder.Capture(router, gameplay);
        const GameplayInputFrame opposed = builder.Consume(2);
        REQUIRE((opposed.moveY == 0.0F && opposed.moveDown && opposed.movePressed && !opposed.moveReleased));
        REQUIRE((!builder.Consume(3).movePressed));

        collector.BeginFrame(3);
        collector.SetKey(Key::W, false);
        router.BeginFrame(collector.Commit());
        builder.Capture(router, gameplay);
        const GameplayInputFrame partialRelease = builder.Consume(4);
        REQUIRE((partialRelease.moveY == -1.0F && partialRelease.moveDown && partialRelease.moveReleased));
    }
}  // namespace
