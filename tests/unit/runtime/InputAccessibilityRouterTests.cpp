#include "Horo/Runtime/InputAccessibility.h"
#include "support/AllocationProbe.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <limits>

namespace Horo::Input {
    namespace {
        /** @brief Drives a complete South-button sample while preserving normal frame-end cleanup. */
        void SampleSouthButton(InputService &input, VirtualGamepad &pad, const FrameNumber frame, const bool down) {
            input.Router().EndFrame();
            input.BeginFrame(frame);
            REQUIRE((down ? pad.Press(GamepadButton::South) : pad.Release(GamepadButton::South)));
            static_cast<void>(input.CommitFrame());
        }

        /** @brief Builds the nearly full mapping inventory and two-binding target used to exercise atomic capacity refusal. */
        std::vector<ActionDescriptor> CapacityActions(const ActionId &target) {
            std::vector<ActionDescriptor> actions;
            for (std::size_t index = 0; index < MaximumAccessibilityMappings - 1; ++index) {
                InputBinding binding{.kind = BindingControlKind::RawGamepadButton, .rawControl = static_cast<std::uint16_t>(index % 256)};
                const auto modifier = index / 256;
                binding.requiredModifiers = {.control = (modifier & 1) != 0, .shift = (modifier & 2) != 0};
                binding.accessibility.digital.toggle = true;
                actions.push_back({ActionId{"play.capacity." + std::to_string(index)},
                                   ActionValueType::Digital,
                                   InputContextId{"play"},
                                   false,
                                   {binding}});
            }
            InputBinding first{.kind = BindingControlKind::Key, .key = Key::K};
            first.accessibility.digital.toggle = true;
            auto second = first;
            second.key = Key::L;
            actions.push_back({target, ActionValueType::Digital, InputContextId{"play"}, false, {first, second}});
            return actions;
        }

        struct MappingFixture final {
            InputService input;
            InputContextToken context;
            ActionId action{"play.accessible"};
            std::uint64_t frame{};

            explicit MappingFixture(const BindingAccessibilityPolicy policy) {
                InputBinding binding{.kind = BindingControlKind::Key, .key = Key::K};
                binding.accessibility = policy;
                REQUIRE(
                    input.Router().SetActionMap({{action, ActionValueType::Digital, InputContextId{"play"}, true, {binding}}}).HasValue());
                context = input.Router().PushContext(InputContextId{"play"}, InputContextKind::Gameplay);
            }

            void Begin(const std::optional<InputSampleTime> time) {
                input.Router().EndFrame();
                input.BeginFrame(++frame, time);
            }

            ActionEvidence Read() {
                return input.Router().ReadActionEvidence(context, action);
            }

            ActionEvidence Sample(const std::optional<InputSampleTime> time, const bool down) {
                Begin(time);
                input.Collector().SetKey(Key::K, down);
                static_cast<void>(input.CommitFrame());
                return Read();
            }
        };
    }  // namespace

    TEST_CASE("Router toggle owns semantic state without changing raw facts or replaying an edge on repeated reads",
              "[input][accessibility][router][allocation]") {
        MappingFixture fixture{{.digital = {.toggle = true}}};
        REQUIRE_FALSE(fixture.Sample(std::nullopt, false).value.down);
        fixture.Begin(std::nullopt);
        fixture.input.Collector().SetKey(Key::K, true);
        const auto &raw = fixture.input.CommitFrame();
        Horo::Tests::AllocationProbe::Measurement allocation;
        ActionEvidence pressed, repeatedRead;
        {
            Horo::Tests::AllocationProbe::ScopedMeasurement probe;
            pressed = fixture.Read();
            repeatedRead = fixture.Read();
            allocation = probe.Snapshot();
        }
        REQUIRE(allocation.requests == 0);
        REQUIRE(pressed.value.down);
        REQUIRE(pressed.value.pressed);
        REQUIRE(repeatedRead.value.down);
        REQUIRE_FALSE(repeatedRead.value.pressed);
        REQUIRE(raw.State(Key::K).pressed);
        REQUIRE(fixture.Sample(std::nullopt, false).value.down);
        const auto off = fixture.Sample(std::nullopt, true);
        REQUIRE_FALSE(off.value.down);
        REQUIRE(off.value.released);
    }

    TEST_CASE("Accessibility setup admits exact mapping bounds and rejects larger identities or binding inventories",
              "[input][accessibility][router][validation]") {
        InputService input;
        ActionDescriptor action{ActionId{std::string(MaximumAccessibilityActionIdBytes, 'a')},
                                ActionValueType::Digital,
                                InputContextId{"play"},
                                false,
                                {}};
        for (std::size_t index = 0; index < MaximumAccessibilityBindingsPerAction; ++index) {
            InputBinding binding{.kind = BindingControlKind::RawGamepadButton, .rawControl = static_cast<std::uint16_t>(index)};
            binding.accessibility.digital.toggle = true;
            action.defaultBindings.push_back(binding);
        }
        REQUIRE(input.Router().SetActionMap({action}).HasValue());
        action.id = ActionId{std::string(MaximumAccessibilityActionIdBytes + 1, 'a')};
        REQUIRE(input.Router().SetActionMap({action}).HasError());
        REQUIRE(input.Router().Actions()[0].id.Value().size() == MaximumAccessibilityActionIdBytes);
        action.id = ActionId{"play.capacity"};
        auto extra = action.defaultBindings.back();
        ++extra.rawControl;
        action.defaultBindings.push_back(extra);
        REQUIRE(input.Router().SetActionMap({action}).HasError());
        REQUIRE(input.Router().Actions()[0].defaultBindings.size() == MaximumAccessibilityBindingsPerAction);
    }

    TEST_CASE("Router hold and repeat use supplied time with distinct activation and repeat edges",
              "[input][accessibility][router][time]") {
        MappingFixture fixture{
            {.digital = {.holdMicroseconds = 100, .repeat = true, .repeatDelayMicroseconds = 50, .repeatIntervalMicroseconds = 20}}};
        REQUIRE_FALSE(fixture.Sample(InputSampleTime{0}, false).value.down);
        REQUIRE_FALSE(fixture.Sample(InputSampleTime{10}, true).value.down);
        REQUIRE_FALSE(fixture.Sample(InputSampleTime{109}, true).value.down);
        const auto held = fixture.Sample(InputSampleTime{110}, true);
        REQUIRE(held.value.pressed);
        REQUIRE(held.value.down);
        REQUIRE_FALSE(held.value.repeated);
        const auto repeat = fixture.Sample(InputSampleTime{160}, true);
        REQUIRE(repeat.value.repeated);
        REQUIRE_FALSE(repeat.value.pressed);
        REQUIRE_FALSE(fixture.Read().value.repeated);
        REQUIRE_FALSE(fixture.Sample(InputSampleTime{170}, true).value.repeated);
        REQUIRE(fixture.Sample(InputSampleTime{180}, true).value.repeated);
        REQUIRE(fixture.Sample(InputSampleTime{190}, false).value.released);
        REQUIRE(fixture.Sample(std::nullopt, true).status == ActionReadStatus::ClockUnavailable);
    }

    TEST_CASE("An unavailable sample cannot hide a clock reversal from sticky repeat bindings",
              "[input][accessibility][router][sticky][time]") {
        const bool reversed = GENERATE(false, true);
        CAPTURE(reversed);
        constexpr InputSampleTime maximum{std::numeric_limits<std::uint64_t>::max()};
        MappingFixture fixture{{.stickyModifiers = true}};
        InputBinding binding{.kind = BindingControlKind::Key, .key = Key::K, .requiredModifiers = {.control = true}};
        binding.accessibility = {.digital = {.repeat = true, .repeatDelayMicroseconds = 0}, .stickyModifiers = true};
        REQUIRE(fixture.input.Router().SetProfile({.overrides = {{fixture.action, {binding}}}}).HasValue());
        REQUIRE_FALSE(fixture.Sample(maximum, false).value.down);
        fixture.Begin(maximum);
        fixture.input.Collector().SetModifiers({.control = true});
        static_cast<void>(fixture.input.CommitFrame());
        fixture.Begin(std::nullopt);
        fixture.input.Collector().SetModifiers({});
        static_cast<void>(fixture.input.CommitFrame());
        REQUIRE(fixture.Read().status == ActionReadStatus::ClockUnavailable);

        const auto resumed = reversed ? InputSampleTime{0} : maximum;
        REQUIRE_FALSE(fixture.Sample(resumed, false).value.down);
        const auto activation = fixture.Sample(resumed, true).value;
        CHECK(activation.pressed == !reversed);
        CHECK_FALSE(activation.repeated);
        CHECK(fixture.Sample(resumed, true).value.repeated == !reversed);
        CHECK_FALSE(fixture.Sample(resumed, true).value.repeated);
    }

    TEST_CASE("Timed cancellation releases retain missing clock cause independently of the current action map",
              "[input][accessibility][router][time][lifetime]") {
        MappingFixture fixture{{.digital = {.holdMicroseconds = 10}}};
        static_cast<void>(fixture.Sample(InputSampleTime{0}, false));
        static_cast<void>(fixture.Sample(InputSampleTime{1}, true));
        REQUIRE(fixture.Sample(InputSampleTime{11}, true).value.down);
        const bool unreadRelease = GENERATE(false, true);
        const bool removed = GENERATE(false, true);
        CAPTURE(unreadRelease, removed);
        if (unreadRelease) {
            fixture.Begin(InputSampleTime{12});
            fixture.input.Collector().SetKey(Key::K, false);
            static_cast<void>(fixture.input.CommitFrame());
        }
        fixture.Begin(std::nullopt);
        static_cast<void>(fixture.input.CommitFrame());
        if (removed)
            REQUIRE(fixture.input.Router().SetActionMap({}).HasValue());
        const auto release = fixture.Read();
        REQUIRE(release.status == ActionReadStatus::ClockUnavailable);
        REQUIRE(release.value.released);
        REQUIRE_FALSE(release.value.down);
        const auto again = fixture.Read();
        REQUIRE_FALSE(again.value.released);
        REQUIRE(again.status == (removed ? ActionReadStatus::Unavailable : ActionReadStatus::ClockUnavailable));
    }

    TEST_CASE("Router observes releases even when an action skips reads and requires the next hold anew",
              "[input][accessibility][router][lifecycle]") {
        MappingFixture fixture{{.digital = {.holdMicroseconds = 10}}};
        static_cast<void>(fixture.Sample(InputSampleTime{0}, false));
        static_cast<void>(fixture.Sample(InputSampleTime{1}, true));
        REQUIRE(fixture.Sample(InputSampleTime{11}, true).value.down);
        fixture.Begin(InputSampleTime{12});
        fixture.input.Collector().SetKey(Key::K, false);
        static_cast<void>(fixture.input.CommitFrame());
        fixture.Begin(InputSampleTime{13});
        fixture.input.Collector().SetKey(Key::K, true);
        static_cast<void>(fixture.input.CommitFrame());
        REQUIRE(fixture.Read().value.released);
        REQUIRE_FALSE(fixture.Read().value.down);
        REQUIRE_FALSE(fixture.Sample(InputSampleTime{22}, true).value.down);
        REQUIRE(fixture.Sample(InputSampleTime{23}, true).value.pressed);
    }

    TEST_CASE("An unread chord key release and repress interrupts a timed sticky hold", "[input][accessibility][router][sticky][time]") {
        const bool toggle = GENERATE(false, true);
        const bool interrupted = GENERATE(false, true);
        CAPTURE(toggle, interrupted);
        MappingFixture fixture{{.stickyModifiers = true}};
        InputBinding binding{.kind = BindingControlKind::Key,
                             .key = Key::K,
                             .chord = {Key::J},
                             .chordSize = 1,
                             .requiredModifiers = {.control = true}};
        binding.accessibility = {.digital = {.toggle = toggle, .holdMicroseconds = 10}, .stickyModifiers = true};
        REQUIRE(fixture.input.Router().SetProfile({.overrides = {{fixture.action, {binding}}}}).HasValue());
        REQUIRE_FALSE(fixture.Sample(InputSampleTime{0}, false).value.down);
        const auto start = [&](const std::uint64_t time) {
            fixture.Begin(InputSampleTime{time});
            fixture.input.Collector().SetModifiers({.control = true});
            static_cast<void>(fixture.input.CommitFrame());
            fixture.Begin(InputSampleTime{time + 1});
            fixture.input.Collector().SetModifiers({});
            fixture.input.Collector().SetKey(Key::J, true);
            fixture.input.Collector().SetKey(Key::K, true);
            static_cast<void>(fixture.input.CommitFrame());
            REQUIRE_FALSE(fixture.Read().value.down);
        };
        start(1);
        fixture.Begin(InputSampleTime{5});
        if (interrupted)
            fixture.input.Collector().SetKey(Key::J, false);
        fixture.input.Collector().SetKey(Key::J, true);
        const auto &raw = fixture.input.CommitFrame();
        REQUIRE(raw.State(Key::J).down);
        REQUIRE(raw.State(Key::J).released == interrupted);
        // Skip the action read for this sample while the primary key remains down.
        const auto threshold = fixture.Sample(InputSampleTime{12}, true).value;
        CHECK(threshold.pressed == !interrupted);
        CHECK(threshold.down == !interrupted);
        if (interrupted) {
            REQUIRE_FALSE(fixture.Sample(InputSampleTime{13}, false).value.down);
            start(14);
            CHECK_FALSE(fixture.Sample(InputSampleTime{24}, true).value.pressed);
            CHECK(fixture.Sample(InputSampleTime{25}, true).value.pressed);
        }
    }

    TEST_CASE("Timed toggles require a continuous hold even across unread samples", "[input][accessibility][router][time]") {
        MappingFixture fixture{{.digital = {.toggle = true, .holdMicroseconds = 10, .repeat = true, .repeatDelayMicroseconds = 20}}};
        REQUIRE_FALSE(fixture.Sample(InputSampleTime{0}, false).value.down);
        bool active = false;
        SECTION("An interrupted first hold cannot activate") {}
        SECTION("An interrupted second hold cannot deactivate or reset repeat timing") {
            REQUIRE_FALSE(fixture.Sample(InputSampleTime{1}, true).value.down);
            REQUIRE(fixture.Sample(InputSampleTime{11}, true).value.pressed);
            REQUIRE(fixture.Sample(InputSampleTime{12}, false).value.down);
            active = true;
        }

        REQUIRE(fixture.Sample(InputSampleTime{20}, true).value.down == active);
        fixture.Begin(InputSampleTime{21});
        fixture.input.Collector().SetKey(Key::K, false);
        static_cast<void>(fixture.input.CommitFrame());
        fixture.Begin(InputSampleTime{29});
        fixture.input.Collector().SetKey(Key::K, true);
        static_cast<void>(fixture.input.CommitFrame());

        const auto resumed = fixture.Sample(InputSampleTime{31}, true).value;
        REQUIRE(resumed.down == active);
        REQUIRE_FALSE(resumed.pressed);
        REQUIRE_FALSE(resumed.released);
        REQUIRE(resumed.repeated == active);
        REQUIRE(fixture.Sample(InputSampleTime{40}, true).value.down == active);
        REQUIRE(fixture.Sample(InputSampleTime{41}, false).value.down == active);
        REQUIRE(fixture.Sample(InputSampleTime{42}, true).value.down == active);
        REQUIRE(fixture.Sample(InputSampleTime{51}, true).value.down == active);
        REQUIRE(fixture.Sample(InputSampleTime{52}, true).value.down != active);
    }

    TEST_CASE("Modal preemption focus loss replacement and backwards time withdraw the old synthetic incarnation",
              "[input][accessibility][router][lifecycle]") {
        MappingFixture fixture{{.digital = {.toggle = true}}};
        static_cast<void>(fixture.Sample(InputSampleTime{0}, false));
        REQUIRE(fixture.Sample(InputSampleTime{1}, true).value.down);
        static_cast<void>(fixture.Sample(InputSampleTime{2}, false));
        auto modal = fixture.input.Router().PushContext(InputContextId{"modal"}, InputContextKind::ModalRoot);
        REQUIRE(fixture.Read().value.released);
        REQUIRE_FALSE(fixture.Read().value.released);
        REQUIRE_FALSE(fixture.Read().value.down);
        modal.Reset();
        static_cast<void>(fixture.Sample(InputSampleTime{3}, false));
        REQUIRE(fixture.Sample(InputSampleTime{4}, true).value.down);
        REQUIRE(fixture.Sample(InputSampleTime{1}, true).value.released);
        REQUIRE_FALSE(fixture.Sample(InputSampleTime{2}, true).value.down);
        static_cast<void>(fixture.Sample(InputSampleTime{3}, false));
        REQUIRE(fixture.Sample(InputSampleTime{4}, true).value.down);
        fixture.Begin(InputSampleTime{5});
        fixture.input.Collector().SetWindowState({.focused = false});
        static_cast<void>(fixture.input.CommitFrame());
        REQUIRE(fixture.Read().value.released);
        REQUIRE_FALSE(fixture.Read().value.down);
    }

    TEST_CASE("Pointer disconnect retires button and wheel toggles without clearing keyboard state",
              "[input][accessibility][router][device]") {
        struct Capture final : IInputCaptureOwner {
            std::optional<CaptureCancellationReason> reason;

            void OnInputCaptureCancelled(const CaptureCancellationReason value) noexcept override {
                reason = value;
            }
        } capture;

        const auto kind = GENERATE(BindingControlKind::PointerButton, BindingControlKind::PointerWheelX, BindingControlKind::PointerWheelY);
        const bool reconnect = GENERATE(false, true);
        InputService input;
        auto &router = input.Router();
        auto &collector = input.Collector();
        const InputContextId play{"play"};
        const ActionId pointer{"play.pointer"}, keyboard{"play.keyboard"};
        InputBinding key{.kind = BindingControlKind::Key, .key = Key::K};
        key.accessibility.digital.toggle = true;
        REQUIRE(router
                    .SetActionMap({{pointer, ActionValueType::Digital, play, true, {{.kind = kind, .accessibility = key.accessibility}}},
                                   {keyboard, ActionValueType::Digital, play, true, {key}}})
                    .HasValue());
        auto context = router.PushContext(play, InputContextKind::Gameplay);
        const auto read = [&](const ActionId &action) {
            return router.ReadAction(context, action, 0);
        };
        const auto activate = [&] {
            collector.SetPointerButton(PointerButton::Primary, true);
            collector.AddPointerWheel(1.0F, 1.0F);
        };
        input.BeginFrame(1);
        static_cast<void>(input.CommitFrame());
        REQUIRE_FALSE(read(pointer).down);
        REQUIRE_FALSE(read(keyboard).down);
        input.BeginFrame(2);
        activate();
        collector.SetKey(Key::K, true);
        static_cast<void>(input.CommitFrame());
        REQUIRE(read(pointer).pressed);
        REQUIRE(read(keyboard).pressed);
        input.BeginFrame(3);
        collector.SetPointerButton(PointerButton::Primary, false);
        collector.SetKey(Key::K, false);
        static_cast<void>(input.CommitFrame());
        REQUIRE(read(pointer).down);
        REQUIRE(read(keyboard).down);
        const auto token = router.CapturePointer(context, PointerButton::Primary, capture);
        REQUIRE(token.HasValue());

        input.BeginFrame(4);
        collector.SetWindowState({.pointerDeviceAvailable = false});
        if (reconnect)
            collector.SetWindowState({.pointerDeviceAvailable = true});
        static_cast<void>(input.CommitFrame());
        CHECK(capture.reason == CaptureCancellationReason::DeviceDisconnected);
        CHECK(read(pointer).released);
        CHECK_FALSE(read(pointer).released);
        CHECK_FALSE(read(pointer).down);
        CHECK(read(keyboard).down);
        input.BeginFrame(5);
        collector.SetWindowState({.pointerDeviceAvailable = true});
        static_cast<void>(input.CommitFrame());
        CHECK_FALSE(read(pointer).down);
        input.BeginFrame(6);
        activate();
        static_cast<void>(input.CommitFrame());
        CHECK(read(pointer).pressed);
    }

    TEST_CASE("Same-frame focus recovery retires gamepad toggles and sequential modifiers without losing assignment",
              "[input][accessibility][router][lifecycle]") {
        MappingFixture fixture{{.digital = {.toggle = true}}};
        auto &router = fixture.input.Router();
        auto &collector = fixture.input.Collector();
        VirtualGamepad pad{collector};
        InputBinding binding{.kind = BindingControlKind::GamepadButton, .gamepadButton = GamepadButton::South};
        binding.requiredModifiers.control = true;
        binding.accessibility = {.digital = {.toggle = true, .holdMicroseconds = 10, .repeat = true, .repeatDelayMicroseconds = 20},
                                 .stickyModifiers = true};
        REQUIRE(router.SetProfile({.overrides = {{fixture.action, {binding}}}}).HasValue());
        fixture.Begin(InputSampleTime{0});
        const auto device = pad.Connect();
        static_cast<void>(fixture.input.CommitFrame());
        REQUIRE(router.AssignGamepad(0, device));
        const auto read = [&] {
            return router.ReadAction(fixture.context, fixture.action, 0);
        };
        const auto sample = [&](const std::uint64_t time, const bool control, const bool down) {
            fixture.Begin(InputSampleTime{time});
            collector.SetModifiers({.control = control});
            REQUIRE((down ? pad.Press(GamepadButton::South) : pad.Release(GamepadButton::South)));
            static_cast<void>(fixture.input.CommitFrame());
            return read();
        };
        REQUIRE_FALSE(read().down);
        REQUIRE_FALSE(sample(0, false, false).down);
        REQUIRE_FALSE(sample(1, true, false).down);
        bool activated = false;
        SECTION("a latched modifier cannot admit a later gamepad hold") {}
        SECTION("a released physical button cannot keep a timed toggle repeating") {
            REQUIRE_FALSE(sample(2, false, true).down);
            REQUIRE(sample(12, false, true).pressed);
            REQUIRE(sample(13, false, false).down);
            activated = true;
        }
        fixture.Begin(InputSampleTime{32});
        collector.SetWindowState({.focused = false});
        collector.SetWindowState({.focused = true});
        static_cast<void>(fixture.input.CommitFrame());
        CHECK(router.PlayerForGamepad(device) == 0);
        const auto recovered = read();
        CHECK(recovered.released == activated);
        CHECK_FALSE(recovered.down);
        CHECK_FALSE(recovered.repeated);
        CHECK_FALSE(read().released);
        CHECK_FALSE(sample(33, false, true).down);
        CHECK_FALSE(sample(43, false, true).down);
        CHECK_FALSE(sample(44, true, false).down);
        CHECK_FALSE(sample(45, false, true).down);
        CHECK(sample(55, false, true).pressed);
    }

    TEST_CASE("Retired action-name leases survive action-map replacement until their original context drains release",
              "[input][accessibility][router][lifetime]") {
        MappingFixture fixture{{.digital = {.toggle = true}}};
        static_cast<void>(fixture.Sample(std::nullopt, false));
        REQUIRE(fixture.Sample(std::nullopt, true).value.down);
        REQUIRE(fixture.input.Router().SetActionMap({}).HasValue());
        REQUIRE(fixture.Read().value.released);
        REQUIRE_FALSE(fixture.Read().value.released);
        REQUIRE_FALSE(fixture.Read().value.down);
        fixture.context.Reset();
        auto next = fixture.input.Router().PushContext(InputContextId{"play"}, InputContextKind::Gameplay);
        REQUIRE_FALSE(fixture.input.Router().ReadAction(next, fixture.action).released);
    }

    TEST_CASE("Ended contexts emit scoped owned withdrawals without invoking dead owners or leaking into replacement contexts",
              "[input][accessibility][router][withdrawal]") {
        RetiredInputActionRelease retained;
        {
            MappingFixture fixture{{.digital = {.toggle = true}}};
            InputBinding first{.kind = BindingControlKind::Key, .key = Key::K};
            first.accessibility.digital.toggle = true;
            auto second = first;
            second.key = Key::L;
            REQUIRE(fixture.input.Router().SetProfile({.overrides = {{fixture.action, {first, second}}}}).HasValue());
            static_cast<void>(fixture.Sample(std::nullopt, false));
            fixture.Begin(std::nullopt);
            fixture.input.Collector().SetKey(Key::K, true);
            fixture.input.Collector().SetKey(Key::L, true);
            static_cast<void>(fixture.input.CommitFrame());
            REQUIRE(fixture.Read().value.down);
            const auto oldIdentity = fixture.input.Router().RoutingState(fixture.context).contextIdentity;
            fixture.context.Reset();
            auto replacement = fixture.input.Router().PushContext(InputContextId{"play"}, InputContextKind::Gameplay);
            REQUIRE(fixture.input.Router().RoutingState(replacement).contextIdentity != oldIdentity);
            REQUIRE_FALSE(fixture.input.Router().ReadAction(replacement, fixture.action).down);
            REQUIRE(fixture.input.Router().TryDequeueRetiredActionRelease(retained));
            REQUIRE(retained.contextIdentity == oldIdentity);
            REQUIRE(retained.action);
            REQUIRE(*retained.action == fixture.action);
            REQUIRE_FALSE(retained.player.has_value());
            auto unchanged = retained;
            REQUIRE_FALSE(fixture.input.Router().TryDequeueRetiredActionRelease(unchanged));
            REQUIRE(unchanged.contextIdentity == retained.contextIdentity);
            REQUIRE(unchanged.action == retained.action);
            fixture.input.Router().EndFrame();
        }
        REQUIRE(retained.action->Value() == "play.accessible");
    }

    TEST_CASE("Router sticky modifiers admit sequential chords and keep an admitted hold until physical release",
              "[input][accessibility][router][sticky]") {
        MappingFixture fixture{{.stickyModifiers = true}};
        InputBinding binding{.kind = BindingControlKind::Key, .key = Key::K, .requiredModifiers = {.control = true}};
        binding.accessibility.stickyModifiers = true;
        REQUIRE(fixture.input.Router().SetProfile({.overrides = {{fixture.action, {binding}}}}).HasValue());
        static_cast<void>(fixture.Sample(std::nullopt, false));
        fixture.Begin(std::nullopt);
        fixture.input.Collector().SetModifiers({.control = true});
        static_cast<void>(fixture.input.CommitFrame());
        static_cast<void>(fixture.Read());
        fixture.Begin(std::nullopt);
        fixture.input.Collector().SetModifiers({});
        static_cast<void>(fixture.input.CommitFrame());
        static_cast<void>(fixture.Read());
        REQUIRE(fixture.Sample(std::nullopt, true).value.pressed);
        REQUIRE(fixture.Sample(std::nullopt, true).value.down);
        REQUIRE(fixture.Sample(std::nullopt, false).value.released);
        REQUIRE_FALSE(fixture.Sample(std::nullopt, true).value.down);
        REQUIRE(fixture.input.Router().Snapshot().State(Key::K).pressed);
        REQUIRE_FALSE(fixture.input.Router().Snapshot().modifiers.control);
    }

    TEST_CASE("Keyboard and pointer transfers withdraw the old player's toggle and require a neutral sample",
              "[input][accessibility][router][transfer]") {
        MappingFixture fixture{{.digital = {.toggle = true}}};
        auto &router = fixture.input.Router();
        SECTION("Keyboard") {}
        SECTION("Pointer") {
            InputBinding pointer{.kind = BindingControlKind::PointerButton, .pointerButton = PointerButton::Primary};
            pointer.accessibility.digital.toggle = true;
            REQUIRE(router.SetProfile({.overrides = {{fixture.action, {pointer}}}}).HasValue());
        }
        const auto read = [&](const PlayerId player) {
            return router.ReadAction(fixture.context, fixture.action, player);
        };
        const auto sample = [&](const bool down) {
            fixture.Begin(std::nullopt);
            fixture.input.Collector().SetKey(Key::K, down);
            fixture.input.Collector().SetPointerButton(PointerButton::Primary, down);
            static_cast<void>(fixture.input.CommitFrame());
        };
        sample(false);
        REQUIRE_FALSE(read(0).down);
        REQUIRE_FALSE(read(1).down);
        sample(true);
        REQUIRE(read(0).pressed);
        router.AssignKeyboardMouse(0);
        CHECK(read(0).down);
        router.AssignKeyboardMouse(1);
        CHECK(read(0).released);
        CHECK_FALSE(read(0).down);
        CHECK_FALSE(read(0).released);
        CHECK_FALSE(read(1).down);
        sample(true);
        CHECK_FALSE(read(1).down);
        sample(false);
        CHECK_FALSE(read(1).down);
        sample(true);
        REQUIRE(read(1).pressed);
        sample(false);
        REQUIRE(read(1).down);
        router.AssignKeyboardMouse(std::nullopt);
        CHECK(read(1).released);
        CHECK_FALSE(read(1).down);
    }

    TEST_CASE("Transferring the keyboard withdraws a gamepad toggle that depends on a keyboard chord",
              "[input][accessibility][router][transfer]") {
        MappingFixture fixture{{.digital = {.toggle = true}}};
        auto &router = fixture.input.Router();
        VirtualGamepad pad{fixture.input.Collector()};
        InputBinding binding{.kind = BindingControlKind::GamepadButton, .gamepadButton = GamepadButton::South};
        binding.chord[0] = Key::K;
        binding.chordSize = 1;
        binding.accessibility.digital.toggle = true;
        REQUIRE(router.SetProfile({.overrides = {{fixture.action, {binding}}}}).HasValue());
        fixture.Begin(std::nullopt);
        const auto device = pad.Connect();
        static_cast<void>(fixture.input.CommitFrame());
        REQUIRE(router.AssignGamepad(0, device));
        const auto read = [&] {
            return router.ReadAction(fixture.context, fixture.action, 0);
        };
        REQUIRE_FALSE(read().down);
        fixture.Begin(std::nullopt);
        fixture.input.Collector().SetKey(Key::K, true);
        REQUIRE(pad.Press(GamepadButton::South));
        static_cast<void>(fixture.input.CommitFrame());
        REQUIRE(read().pressed);
        router.AssignKeyboardMouse(1);
        CHECK(read().released);
        CHECK_FALSE(read().down);
        CHECK(router.PlayerForGamepad(device) == 0);
    }

    TEST_CASE("Player-scoped gamepad holds and repeats observe modifiers only with keyboard ownership",
              "[input][accessibility][router][time]") {
        const auto toggle = GENERATE(false, true);
        MappingFixture fixture{{.digital = {.toggle = true}}};
        auto &router = fixture.input.Router();
        VirtualGamepad pad{fixture.input.Collector()};
        InputBinding binding{.kind = BindingControlKind::GamepadButton, .gamepadButton = GamepadButton::South};
        binding.accessibility.digital = {.toggle = toggle, .holdMicroseconds = 10, .repeat = true, .repeatDelayMicroseconds = 20};
        REQUIRE(router.SetProfile({.overrides = {{fixture.action, {binding}}}}).HasValue());
        fixture.Begin(InputSampleTime{0});
        const auto device = pad.Connect();
        static_cast<void>(fixture.input.CommitFrame());
        REQUIRE(router.AssignGamepad(1, device));
        bool interrupted = false;
        SECTION("another player owns the keyboard") {
            router.AssignKeyboardMouse(0);
        }
        SECTION("no player owns the keyboard") {
            router.AssignKeyboardMouse(std::nullopt);
        }
        SECTION("the gamepad player owns the keyboard") {
            router.AssignKeyboardMouse(1);
            interrupted = true;
        }
        const auto read = [&] {
            return router.ReadAction(fixture.context, fixture.action, 1);
        };
        REQUIRE_FALSE(read().down);
        fixture.Begin(InputSampleTime{1});
        REQUIRE(pad.Press(GamepadButton::South));
        static_cast<void>(fixture.input.CommitFrame());
        REQUIRE_FALSE(read().down);
        const auto sample = [&](const std::uint64_t time, const bool control) {
            fixture.Begin(InputSampleTime{time});
            fixture.input.Collector().SetModifiers({.control = control});
            static_cast<void>(fixture.input.CommitFrame());
        };
        sample(10, true);
        sample(11, false);
        CHECK(read().pressed == !interrupted);
        sample(30, true);
        CHECK_FALSE(read().repeated);
        sample(31, true);
        const auto repeat = read();
        CHECK(repeat.down == !interrupted);
        CHECK(repeat.repeated == !interrupted);
        CHECK_FALSE(repeat.released);
        CHECK_FALSE(read().repeated);
    }

    TEST_CASE("An unmodified gamepad press cannot consume another player's sequential modifier",
              "[input][accessibility][router][sticky][device]") {
        const auto aggregate = GENERATE(false, true);
        CAPTURE(aggregate);
        MappingFixture fixture{{.stickyModifiers = true}};
        auto &router = fixture.input.Router();
        VirtualGamepad pad{fixture.input.Collector()};
        InputBinding keyboard{.kind = BindingControlKind::Key, .key = Key::K, .requiredModifiers = {.control = true}};
        InputBinding gamepad{.kind = BindingControlKind::GamepadButton, .gamepadButton = GamepadButton::South};
        keyboard.accessibility.stickyModifiers = true;
        gamepad.accessibility.stickyModifiers = true;
        REQUIRE(router.SetProfile({.overrides = {{fixture.action, {keyboard, gamepad}}}}).HasValue());
        fixture.Begin(std::nullopt);
        const auto device = pad.Connect();
        static_cast<void>(fixture.input.CommitFrame());
        REQUIRE(router.AssignGamepad(1, device));
        const auto keyboardRead = [&] {
            return router.ReadAction(fixture.context, fixture.action, aggregate ? std::nullopt : std::optional<PlayerId>{0});
        };
        const auto padRead = [&] {
            return router.ReadAction(fixture.context, fixture.action, 1);
        };
        fixture.Begin(std::nullopt);  // Re-arm the modifier latch after assignment.
        static_cast<void>(fixture.input.CommitFrame());
        REQUIRE_FALSE(keyboardRead().down);
        REQUIRE_FALSE(padRead().down);
        fixture.Begin(std::nullopt);
        fixture.input.Collector().SetModifiers({.control = true});
        static_cast<void>(fixture.input.CommitFrame());
        fixture.Begin(std::nullopt);
        fixture.input.Collector().SetModifiers({});
        REQUIRE(pad.Press(GamepadButton::South));
        static_cast<void>(fixture.input.CommitFrame());
        REQUIRE(padRead().pressed);
        CHECK_FALSE(padRead().pressed);
        fixture.Begin(std::nullopt);
        REQUIRE(pad.Release(GamepadButton::South));
        fixture.input.Collector().SetKey(Key::K, true);
        static_cast<void>(fixture.input.CommitFrame());
        CHECK(keyboardRead().pressed);
        CHECK_FALSE(keyboardRead().pressed);
    }

    TEST_CASE("A reassigned keyboard keeps aggregate sticky chords but cannot transfer a player latch",
              "[input][accessibility][router][transfer]") {
        MappingFixture fixture{{.stickyModifiers = true}};
        auto &router = fixture.input.Router();
        InputBinding binding{.kind = BindingControlKind::Key, .key = Key::K, .requiredModifiers = {.control = true}};
        binding.accessibility.stickyModifiers = true;
        REQUIRE(router.SetProfile({.overrides = {{fixture.action, {binding}}}}).HasValue());
        REQUIRE_FALSE(fixture.Sample(std::nullopt, false).value.down);
        REQUIRE_FALSE(router.ReadAction(fixture.context, fixture.action, 1).down);
        const auto modifiers = [&](const bool control) {
            fixture.Begin(std::nullopt);
            fixture.input.Collector().SetModifiers({.control = control});
            static_cast<void>(fixture.input.CommitFrame());
        };
        modifiers(true);
        modifiers(false);
        router.AssignKeyboardMouse(1);
        modifiers(false);
        REQUIRE_FALSE(router.ReadAction(fixture.context, fixture.action, 1).down);
        fixture.Begin(std::nullopt);
        fixture.input.Collector().SetKey(Key::K, true);
        static_cast<void>(fixture.input.CommitFrame());
        CHECK_FALSE(router.ReadAction(fixture.context, fixture.action, 1).down);
        CHECK(fixture.Read().value.pressed);
        CHECK_FALSE(fixture.Sample(std::nullopt, false).value.down);
        modifiers(true);
        modifiers(false);
        fixture.Begin(std::nullopt);
        fixture.input.Collector().SetKey(Key::K, true);
        static_cast<void>(fixture.input.CommitFrame());
        CHECK(router.ReadAction(fixture.context, fixture.action, 1).pressed);
    }

    TEST_CASE("Profile rejection preserves live state while accepted rebinding withdraws the previous mapping first",
              "[input][accessibility][router][profile]") {
        MappingFixture fixture{{.digital = {.toggle = true}}};
        static_cast<void>(fixture.Sample(std::nullopt, false));
        REQUIRE(fixture.Sample(std::nullopt, true).value.down);
        static_cast<void>(fixture.Sample(std::nullopt, false));
        InputBinding replacement{.kind = BindingControlKind::Key, .key = Key::L};
        replacement.accessibility.digital.toggle = true;
        replacement.accessibility.digital.repeatIntervalMicroseconds = 0;
        REQUIRE(fixture.input.Router().SetProfile({.overrides = {{fixture.action, {replacement}}}}).HasError());
        REQUIRE(fixture.Read().value.down);
        replacement.accessibility.digital.repeatIntervalMicroseconds = 100000;
        REQUIRE(fixture.input.Router().SetProfile({.overrides = {{fixture.action, {replacement}}}}).HasValue());
        REQUIRE(fixture.Read().value.released);
        REQUIRE_FALSE(fixture.Read().value.down);
        fixture.Begin(std::nullopt);
        fixture.input.Collector().SetKey(Key::L, true);
        static_cast<void>(fixture.input.CommitFrame());
        REQUIRE(fixture.Read().value.pressed);
        REQUIRE(fixture.Read().value.down);
    }

    TEST_CASE("Device inventory changes discard a sequential modifier latch before another physical binding can use it",
              "[input][accessibility][router][sticky][device]") {
        MappingFixture fixture{{.stickyModifiers = true}};
        InputBinding binding{.kind = BindingControlKind::Key, .key = Key::K, .requiredModifiers = {.control = true}};
        binding.accessibility.stickyModifiers = true;
        REQUIRE(fixture.input.Router().SetProfile({.overrides = {{fixture.action, {binding}}}}).HasValue());
        static_cast<void>(fixture.Sample(std::nullopt, false));
        fixture.Begin(std::nullopt);
        fixture.input.Collector().SetModifiers({.control = true});
        static_cast<void>(fixture.input.CommitFrame());
        fixture.Begin(std::nullopt);
        fixture.input.Collector().SetModifiers({});
        static_cast<void>(fixture.input.CommitFrame());
        fixture.Begin(std::nullopt);
        static_cast<void>(fixture.input.Collector().ConnectGamepad("New device"));
        fixture.input.Collector().SetKey(Key::K, true);
        static_cast<void>(fixture.input.CommitFrame());
        REQUIRE_FALSE(fixture.Read().value.down);
        REQUIRE(fixture.input.Router().Snapshot().State(Key::K).pressed);
    }

    TEST_CASE("Next sample reclaims drained mapping identities for hosts without an explicit frame-end call",
              "[input][accessibility][router][lifetime][capacity]") {
        MappingFixture fixture{{.digital = {.toggle = true}}};
        for (std::size_t index = 0; index < MaximumAccessibilityMappings + 1; ++index) {
            REQUIRE(fixture.input.Router().SetProfile({}).HasValue());
            fixture.input.BeginFrame(++fixture.frame);
            fixture.input.Collector().SetKey(Key::K, false);
            static_cast<void>(fixture.input.CommitFrame());
            REQUIRE(fixture.Read().status == ActionReadStatus::Resolved);
            fixture.input.BeginFrame(++fixture.frame);
            fixture.input.Collector().SetKey(Key::K, true);
            static_cast<void>(fixture.input.CommitFrame());
            REQUIRE(fixture.Read().value.pressed);
            REQUIRE(fixture.input.Router().SetProfile({}).HasValue());
            REQUIRE(fixture.Read().value.released);
        }
    }

    TEST_CASE("Host input cutoffs reclaim ended context slots without stealing live cancellation releases",
              "[input][accessibility][router][withdrawal][capacity]") {
        MappingFixture fixture{{.digital = {.toggle = true}}};
        const auto sample = [&](const bool down) {
            fixture.input.BeginFrame(++fixture.frame);
            fixture.input.Collector().SetKey(Key::K, down);
            static_cast<void>(fixture.input.CommitFrame());
            return fixture.Read();
        };
        for (std::size_t index = 0; index < MaximumAccessibilityMappings + 1; ++index) {
            static_cast<void>(sample(false));
            const auto pressed = sample(true);
            REQUIRE(pressed.status == ActionReadStatus::Resolved);
            REQUIRE(pressed.value.down);
            const auto oldIdentity = fixture.input.Router().RoutingState(fixture.context).contextIdentity;
            fixture.context.Reset();
            fixture.context = fixture.input.Router().PushContext(InputContextId{"play"}, InputContextKind::Gameplay);
            // The production host drains after committing the next snapshot, without calling a removed owner.
            fixture.input.BeginFrame(++fixture.frame);
            static_cast<void>(fixture.input.CommitFrame());
            RetiredInputActionRelease retired;
            REQUIRE(fixture.input.Router().TryDequeueRetiredActionRelease(retired));
            REQUIRE(retired.contextIdentity == oldIdentity);
            REQUIRE(retired.action);
            REQUIRE(*retired.action == fixture.action);
            REQUIRE_FALSE(fixture.input.Router().TryDequeueRetiredActionRelease(retired));
            REQUIRE_FALSE(fixture.Read().value.released);
            REQUIRE_FALSE(fixture.Read().value.down);
        }
        static_cast<void>(sample(false));
        REQUIRE(sample(true).value.down);
        auto modal = fixture.input.Router().PushContext(InputContextId{"modal"}, InputContextKind::ModalRoot);
        RetiredInputActionRelease retired;
        REQUIRE_FALSE(fixture.input.Router().TryDequeueRetiredActionRelease(retired));
        REQUIRE(fixture.Read().value.released);
        REQUIRE_FALSE(fixture.Read().value.down);
    }

    TEST_CASE("Assigned device changes retain old-player release ownership and require fresh input for the new player",
              "[input][accessibility][router][device]") {
        InputService input;
        VirtualGamepad pad{input.Collector()};
        InputBinding binding{.kind = BindingControlKind::GamepadButton, .gamepadButton = GamepadButton::South};
        binding.accessibility.digital.toggle = true;
        const ActionId action{"play.device"};
        REQUIRE(input.Router().SetActionMap({{action, ActionValueType::Digital, InputContextId{"play"}, true, {binding}}}).HasValue());
        auto context = input.Router().PushContext(InputContextId{"play"}, InputContextKind::Gameplay);
        input.BeginFrame(1);
        const auto oldDevice = pad.Connect();
        static_cast<void>(input.CommitFrame());
        REQUIRE(input.Router().AssignGamepad(0, oldDevice));
        REQUIRE_FALSE(input.Router().ReadAction(context, action, 0).down);
        SampleSouthButton(input, pad, 2, true);
        REQUIRE(input.Router().ReadAction(context, action, 0).down);
        REQUIRE(input.Router().AssignGamepad(1, oldDevice));
        REQUIRE_FALSE(input.Router().ReadAction(context, action).released);
        REQUIRE(input.Router().ReadAction(context, action, 0).released);
        REQUIRE_FALSE(input.Router().ReadAction(context, action, 1).down);
        SampleSouthButton(input, pad, 3, false);
        REQUIRE_FALSE(input.Router().ReadAction(context, action, 1).down);
        SampleSouthButton(input, pad, 4, true);
        REQUIRE(input.Router().ReadAction(context, action, 1).down);
        input.Router().EndFrame();
        input.BeginFrame(5);
        pad.Disconnect();
        static_cast<void>(input.CommitFrame());
        REQUIRE(input.Router().ReadAction(context, action, 1).released);
        REQUIRE_FALSE(input.Router().ReadAction(context, action, 1).down);
        input.Router().EndFrame();
        input.BeginFrame(6);
        const auto replacement = pad.Connect();
        REQUIRE(replacement != oldDevice);
        REQUIRE(pad.Press(GamepadButton::South));
        static_cast<void>(input.CommitFrame());
        REQUIRE(input.Router().AssignGamepad(1, replacement));
        REQUIRE_FALSE(input.Router().ReadAction(context, action, 1).down);
        SampleSouthButton(input, pad, 7, false);
        REQUIRE_FALSE(input.Router().ReadAction(context, action, 1).down);
        SampleSouthButton(input, pad, 8, true);
        const auto fresh = input.Router().ReadActionEvidence(context, action, 1);
        REQUIRE(fresh.value.down);
        REQUIRE(fresh.source.has_value());
        REQUIRE(fresh.source->gamepad == replacement);

        SampleSouthButton(input, pad, 9, false);
        const auto revision = input.Router().RoutingState(context).assignmentRevision;
        SECTION("Late cleanup for the retired device") {
            input.Router().UnassignGamepad(oldDevice);
        }
        SECTION("Host confirms the same assignment") {
            REQUIRE(input.Router().AssignGamepad(1, replacement));
        }
        CHECK(input.Router().RoutingState(context).assignmentRevision == revision);
        const auto latched = input.Router().ReadAction(context, action, 1);
        CHECK(latched.down);
        CHECK_FALSE(latched.released);
    }

    TEST_CASE("Gamepad reassignment retires only toggles on transferred and displaced devices", "[input][accessibility][router][device]") {
        InputService input;
        auto &router = input.Router();
        VirtualGamepad first{input.Collector()}, second{input.Collector()}, peer{input.Collector()};
        InputBinding binding{.kind = BindingControlKind::GamepadButton, .gamepadButton = GamepadButton::South};
        binding.accessibility.digital.toggle = true;
        const ActionId action{"play.toggle"};
        REQUIRE(router.SetActionMap({{action, ActionValueType::Digital, InputContextId{"play"}, true, {binding}}}).HasValue());
        auto context = router.PushContext(InputContextId{"play"}, InputContextKind::Gameplay);
        input.BeginFrame(1);
        const std::array devices{first.Connect(), second.Connect(), peer.Connect()};
        static_cast<void>(input.CommitFrame());
        for (PlayerId player = 0; player < devices.size(); ++player)
            REQUIRE(router.AssignGamepad(player, devices[player]));
        for (PlayerId player = 0; player < devices.size(); ++player)
            REQUIRE_FALSE(router.ReadAction(context, action, player).down);
        router.EndFrame();
        input.BeginFrame(2);
        for (auto *pad : {&first, &second, &peer})
            REQUIRE(pad->Press(GamepadButton::South));
        static_cast<void>(input.CommitFrame());
        for (PlayerId player = 0; player < devices.size(); ++player)
            REQUIRE(router.ReadAction(context, action, player).down);
        router.EndFrame();
        input.BeginFrame(3);
        for (auto *pad : {&first, &second, &peer})
            REQUIRE(pad->Release(GamepadButton::South));
        static_cast<void>(input.CommitFrame());

        router.AssignKeyboardMouse(1);
        CHECK(router.ReadAction(context, action, 0).down);
        CHECK(router.ReadAction(context, action, 1).down);
        REQUIRE(router.AssignGamepad(1, first.Id()));
        CHECK(router.ReadAction(context, action, 0).released);
        CHECK(router.ReadAction(context, action, 1).released);
        const auto retained = router.ReadAction(context, action, 2);
        CHECK(retained.down);
        CHECK_FALSE(retained.released);
        router.UnassignGamepad(peer.Id());
        CHECK(router.ReadAction(context, action, 2).released);
        CHECK_FALSE(router.ReadAction(context, action, 2).released);
    }

    TEST_CASE("Mapping capacity refusal rolls back consumed raw edges and every uncommitted candidate",
              "[input][accessibility][router][capacity]") {
        InputService input;
        const ActionId target{"play.target"};
        REQUIRE(input.Router().SetActionMap(CapacityActions(target)).HasValue());
        auto old = input.Router().PushContext(InputContextId{"play"}, InputContextKind::Gameplay);
        input.BeginFrame(1);
        const auto device = input.Collector().ConnectGamepad("Capacity fixture", false, 256);
        static_cast<void>(input.CommitFrame());
        for (std::size_t index = 0; index < MaximumAccessibilityMappings - 1; ++index)
            REQUIRE(input.Router().ReadActionEvidence(old, input.Router().Actions()[index].id).status == ActionReadStatus::Resolved);
        for (std::size_t group = 0; group < 4; ++group) {
            input.BeginFrame(group + 2);
            input.Collector().SetModifiers({.control = (group & 1) != 0, .shift = (group & 2) != 0});
            for (std::size_t button = 0; button < 256; ++button) {
                REQUIRE(input.Collector().SetRawGamepadButton(device, button, false));
                REQUIRE(input.Collector().SetRawGamepadButton(device, button, true));
            }
            static_cast<void>(input.CommitFrame());
            for (std::size_t index = 0; index < MaximumAccessibilityMappings - 1; ++index)
                static_cast<void>(input.Router().ReadAction(old, input.Router().Actions()[index].id));
        }
        auto next = input.Router().PushContext(InputContextId{"play"}, InputContextKind::Gameplay);
        REQUIRE(input.Router().ReadActionEvidence(next, target).status == ActionReadStatus::CapacityExceeded);
        GameplayInputFrameBuilder frames{{}, {}, target, {}};
        frames.Capture(input.Router(), next);
        REQUIRE(frames.LastCaptureStatus() == ActionReadStatus::CapacityExceeded);
        REQUIRE(frames.Consume(1) == GameplayInputFrame{.tick = 1});
        input.BeginFrame(6);
        input.Collector().SetModifiers({});
        input.Collector().SetKey(Key::K, true);
        input.Collector().SetKey(Key::L, true);
        static_cast<void>(input.CommitFrame());
        REQUIRE(input.Router().ReadActionEvidence(next, target).status == ActionReadStatus::CapacityExceeded);
        REQUIRE(input.Router().ConsumeKey(next, Key::K));
        REQUIRE(input.Router().ConsumeKey(next, Key::L));
        for (std::size_t index = 0; index < MaximumAccessibilityMappings - 1; ++index)
            REQUIRE(input.Router().ReadAction(old, input.Router().Actions()[index].id).released);
        input.Router().EndFrame();
        input.BeginFrame(7);
        static_cast<void>(input.CommitFrame());
        const auto afterCleanup = input.Router().ReadActionEvidence(next, target);
        REQUIRE(afterCleanup.status == ActionReadStatus::Resolved);
        REQUIRE_FALSE(afterCleanup.value.down);
        REQUIRE_FALSE(afterCleanup.value.pressed);
    }
}  // namespace Horo::Input
