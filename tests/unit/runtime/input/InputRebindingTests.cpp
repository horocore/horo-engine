#include "Horo/Runtime/Input.h"
#include "helpers/input/BindingCaptureFixture.h"
#include "support/AllocationProbe.h"
#include "support/OwnedTestDirectory.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <thread>

namespace {
    using namespace Horo::Input;

    using CaptureFixture = Horo::Input::Tests::CaptureFixture;

    TEST_CASE("Pause-menu and editor capture commit the same typed keyboard pointer and gamepad bindings", "[input][rebinding]") {
        CaptureFixture fixture;
        auto &collector = fixture.Begin();
        BindingControlKind expected{BindingControlKind::Key};
        SECTION("Keyboard") {
            collector.SetKey(Key::J, true);
            expected = BindingControlKind::Key;
        }
        SECTION("Pointer") {
            collector.SetPointerButton(PointerButton::Secondary, true);
            expected = BindingControlKind::PointerButton;
        }
        SECTION("Canonical gamepad") {
            REQUIRE(collector.SetGamepadButton(fixture.pad, GamepadButton::East, true));
            expected = BindingControlKind::GamepadButton;
        }
        SECTION("Unknown gamepad") {
            REQUIRE(collector.SetRawGamepadButton(fixture.raw, 0, true));
            expected = BindingControlKind::RawGamepadButton;
        }
        (void)fixture.input.CommitFrame();
        const auto before = Horo::Tests::AllocationProbe::Count();
        const auto result = fixture.capture->Poll(fixture.input.Router(), fixture.owner);
        const auto after = Horo::Tests::AllocationProbe::Count();
        REQUIRE(before == after);
        REQUIRE(result.status == BindingCaptureStatus::Captured);
        REQUIRE(result.binding);
        REQUIRE(result.binding->kind == expected);
        REQUIRE_FALSE(fixture.input.Router().ReadAction(fixture.owner, ActionId{"pause.submit"}).down);
        fixture.owner.Reset();
        REQUIRE_FALSE(fixture.input.Router().ReadAction(fixture.gameplay, ActionId{"jump"}).down);

        const Horo::Tests::OwnedTestDirectory directory{"horo-rebinding-session"};
        const BindingProfilePaths paths{{}, directory.Path() / "editor.json", directory.Path() / "project.json"};
        REQUIRE(CommitBindingProfileChange(fixture.input.Router(), paths, BindingProfileScope::ProjectUser,
                                           {ActionId{"jump"}, {*result.binding}})
                    .HasValue());
        const std::array ordered{paths.editorUser, paths.projectUser};
        const auto restored = LoadBindingProfileLayers(ordered);
        REQUIRE(restored.HasValue());
        REQUIRE(restored.Value().overrides.front().bindings.front() == *result.binding);
        REQUIRE_FALSE(std::filesystem::exists(paths.editorUser));
    }

    TEST_CASE("Resting unknown-controller axes require deliberate movement before capture", "[input][rebinding]") {
        CaptureFixture fixture{InputContextKind::ModalRoot, -1.0F, ActionValueType::Digital, RawAxisCaptureRange::RestingNegativeOne};
        fixture.Begin();
        REQUIRE(fixture.Poll().status == BindingCaptureStatus::Pending);
        REQUIRE(fixture.capture->Poll(fixture.input.Router(), fixture.owner).status == BindingCaptureStatus::Pending);
        REQUIRE(fixture.Begin().SetRawGamepadAxis(fixture.raw, 0, 1.0F));
        const auto result = fixture.Poll();
        REQUIRE(result.status == BindingCaptureStatus::Captured);
        REQUIRE(result.binding->kind == BindingControlKind::RawGamepadAxis);
        REQUIRE(result.binding->rawControl == 0);
        REQUIRE(result.binding->deadzoneKind == DeadzoneKind::UnipolarFromNegativeOne);
    }

    TEST_CASE("Keyboard and pointer captures preserve modifiers without imposing them on gamepads", "[input][rebinding]") {
        CaptureFixture fixture;
        auto &collector = fixture.Begin();
        collector.SetModifiers({.control = true, .shift = true});
        bool gamepad{};
        SECTION("Key") {
            collector.SetKey(Key::K, true);
        }
        SECTION("Pointer button") {
            collector.SetPointerButton(PointerButton::Secondary, true);
        }
        SECTION("Horizontal wheel") {
            collector.AddPointerWheel(1.0F, 0.0F);
        }
        SECTION("Vertical wheel") {
            collector.AddPointerWheel(0.0F, 1.0F);
        }
        SECTION("Gamepad") {
            REQUIRE(collector.SetGamepadButton(fixture.pad, GamepadButton::East, true));
            gamepad = true;
        }
        const auto result = fixture.Poll();
        REQUIRE(result.status == BindingCaptureStatus::Captured);
        REQUIRE(result.binding);
        const ModifierState expected = gamepad ? ModifierState{} : ModifierState{.control = true, .shift = true};
        CHECK(result.binding->requiredModifiers == expected);
    }

    TEST_CASE("Negative axis and wheel capture orientation follows the action value shape", "[input][rebinding]") {
        CaptureFixture fixture;
        const auto shape = GENERATE(ActionValueType::Digital, ActionValueType::Axis1D, ActionValueType::Axis2D);
        REQUIRE(
            fixture.input.Router()
                .SetActionMap({{ActionId{"jump"}, shape, fixture.gameplayId, true, {{.kind = BindingControlKind::Key, .key = Key::Space}}}})
                .HasValue());
        REQUIRE(fixture.Begin().SetRawGamepadAxis(fixture.raw, 0, 0.0F));
        (void)fixture.input.CommitFrame();
        auto capture = InputBindingCapture::Create(fixture.input.Router(), fixture.owner, ActionId{"jump"});
        REQUIRE(capture.HasValue());
        fixture.capture.emplace(std::move(capture).Value());
        auto &collector = fixture.Begin();
        SECTION("Canonical axis") {
            REQUIRE(collector.SetGamepadAxis(fixture.pad, GamepadAxis::LeftX, -1.0F));
        }
        SECTION("Raw axis") {
            // The fixture's raw trigger starts at -1; move to center, then deliberately back.
            REQUIRE(collector.SetRawGamepadAxis(fixture.raw, 0, 0.0F));
            REQUIRE(fixture.Poll().status == BindingCaptureStatus::Pending);
            REQUIRE(fixture.Begin().SetRawGamepadAxis(fixture.raw, 0, -1.0F));
        }
        SECTION("Horizontal wheel") {
            collector.AddPointerWheel(-1.0F, 0.0F);
        }
        SECTION("Vertical wheel") {
            collector.AddPointerWheel(0.0F, -1.0F);
        }
        const auto result = fixture.Poll();
        REQUIRE(result.status == BindingCaptureStatus::Captured);
        REQUIRE(result.binding);
        CHECK(result.binding->scale == (shape == ActionValueType::Digital ? 1.0F : -1.0F));
    }

    TEST_CASE("Rebinding cancels on Escape focus loss modal preemption and reused device generations", "[input][rebinding]") {
        CaptureFixture fixture;
        auto &collector = fixture.Begin();
        std::optional<InputContextToken> dialog;
        SECTION("Escape") {
            collector.SetKey(Key::Escape, true);
        }
        SECTION("Focus loss") {
            collector.SetWindowState({.focused = false});
        }
        SECTION("Modal preemption") {
            dialog.emplace(fixture.input.Router().PushContext(InputContextId{"dialog"}, InputContextKind::NativeDialog));
        }
        SECTION("Reused slot") {
            REQUIRE(collector.DisconnectGamepad(fixture.pad));
            const auto replacement = collector.ConnectGamepad("replacement");
            REQUIRE(replacement.slot == fixture.pad.slot);
            REQUIRE(replacement != fixture.pad);
        }
        const auto result = fixture.Poll();
        REQUIRE(result.status == BindingCaptureStatus::Cancelled);
        REQUIRE_FALSE(result.binding);
        REQUIRE(fixture.capture->Poll(fixture.input.Router(), fixture.owner).status == BindingCaptureStatus::Cancelled);
    }

    TEST_CASE("Focus recovery in the same frame cancels only the prior rebinding capture", "[input][rebinding]") {
        CaptureFixture fixture;
        auto &collector = fixture.Begin();
        collector.SetWindowState({.focused = false});
        collector.SetWindowState({.focused = true});
        auto &router = fixture.input.Router();

        SECTION("A new capture starts from the recovered frame") {
            (void)fixture.input.CommitFrame();
            auto created = InputBindingCapture::Create(router, fixture.owner, ActionId{"jump"});
            REQUIRE(created.HasValue());
            auto fresh = std::move(created).Value();
            CHECK(fresh.Poll(router, fixture.owner).status == BindingCaptureStatus::Pending);
            fixture.Begin().SetKey(Key::J, true);
            (void)fixture.input.CommitFrame();
            const auto result = fresh.Poll(router, fixture.owner);
            REQUIRE(result.status == BindingCaptureStatus::Captured);
            REQUIRE(result.binding);
            CHECK(result.binding->key == Key::J);
        }
        SECTION("An existing capture cannot bind post-recovery input") {
            SECTION("Keyboard") {
                collector.SetKey(Key::J, true);
            }
            SECTION("Pointer") {
                collector.SetPointerButton(PointerButton::Secondary, true);
            }
            SECTION("Gamepad") {
                REQUIRE(collector.SetGamepadButton(fixture.pad, GamepadButton::East, true));
            }
            REQUIRE(fixture.input.CommitFrame().window.focused);
            const auto before = Horo::Tests::AllocationProbe::Count();
            const auto result = fixture.capture->Poll(router, fixture.owner);
            const auto after = Horo::Tests::AllocationProbe::Count();
            CHECK(before == after);
            CHECK(result.status == BindingCaptureStatus::Cancelled);
            CHECK_FALSE(result.binding);
            CHECK_FALSE(router.IsContextActive(fixture.owner));
            fixture.Begin().SetKey(Key::K, true);
            CHECK(fixture.Poll().status == BindingCaptureStatus::Cancelled);
        }
    }

    TEST_CASE("Rebinding remembers interruptions across unobserved frames", "[input][rebinding]") {
        CaptureFixture fixture{InputContextKind::FocusedGuiWidget};
        auto &router = fixture.input.Router();
        auto &collector = fixture.Begin();
        std::optional<GamepadDeviceId> temporary;
        bool interrupted = true;
        SECTION("Focus lost and restored") {
            collector.SetWindowState({.focused = false});
            collector.SetWindowState({.focused = true});
        }
        SECTION("Escape pressed and released") {
            collector.SetKey(Key::Escape, true);
            collector.SetKey(Key::Escape, false);
        }
        SECTION("Pointer reconnected") {
            collector.SetWindowState({.pointerDeviceAvailable = false});
            collector.SetWindowState({.pointerDeviceAvailable = true});
        }
        SECTION("Temporary gamepad") {
            temporary = collector.ConnectGamepad("temporary");
        }
        SECTION("Peer takes focus then leaves before polling") {
            auto peer = router.PushContext(InputContextId{"other.widget"}, InputContextKind::FocusedGuiWidget);
            REQUIRE(router.IsContextActive(peer));
        }
        SECTION("Unrelated lower context and ordinary input do not interrupt") {
            auto lower = router.PushContext(InputContextId{"play"}, InputContextKind::Gameplay);
            REQUIRE_FALSE(router.IsContextActive(lower));
            REQUIRE(collector.SetGamepadAxis(fixture.pad, GamepadAxis::LeftX, 0.1F));
            interrupted = false;
        }
        (void)fixture.input.CommitFrame();
        auto &next = fixture.Begin();
        if (temporary)
            REQUIRE(next.DisconnectGamepad(*temporary));
        next.SetKey(Key::J, true);
        (void)fixture.input.CommitFrame();
        REQUIRE(router.IsContextActive(fixture.owner));
        auto moved = std::move(*fixture.capture);
        const auto before = Horo::Tests::AllocationProbe::Count();
        const auto result = moved.Poll(router, fixture.owner);
        const auto after = Horo::Tests::AllocationProbe::Count();
        CHECK(before == after);
        CHECK(result.status == (interrupted ? BindingCaptureStatus::Cancelled : BindingCaptureStatus::Captured));
        CHECK(result.binding.has_value() == !interrupted);
        CHECK(moved.Poll(router, fixture.owner).status == BindingCaptureStatus::Cancelled);
    }

    TEST_CASE("A fresh keyboard rebind survives a continuously absent pointer", "[input][rebinding]") {
        CaptureFixture fixture;
        fixture.Begin().SetWindowState({.pointerDeviceAvailable = false});
        (void)fixture.input.CommitFrame();
        auto &router = fixture.input.Router();
        auto fresh = InputBindingCapture::Create(router, fixture.owner, ActionId{"jump"});
        REQUIRE(fresh.HasValue());
        *fixture.capture = std::move(fresh).Value();
        CHECK(fixture.capture->Poll(router, fixture.owner).status == BindingCaptureStatus::Pending);
        fixture.Begin().SetKey(Key::K, true);
        const auto result = fixture.Poll();
        REQUIRE(result.status == BindingCaptureStatus::Captured);
        REQUIRE(result.binding);
        CHECK(result.binding->key == Key::K);
    }

    TEST_CASE("A newer focused widget preempts binding capture without losing its own context", "[input][rebinding]") {
        CaptureFixture fixture{InputContextKind::FocusedGuiWidget};
        auto peer = fixture.input.Router().PushContext(InputContextId{"other.widget"}, InputContextKind::FocusedGuiWidget);
        fixture.Begin().SetKey(Key::J, true);
        REQUIRE(fixture.Poll().status == BindingCaptureStatus::Cancelled);
        fixture.owner.Reset();
        fixture.Begin();
        (void)fixture.input.CommitFrame();
        fixture.Begin();
        (void)fixture.input.CommitFrame();
        CHECK(fixture.input.Router().IsContextActive(peer));
        CHECK_FALSE(fixture.input.Router().IsContextActive(fixture.gameplay));
    }

    TEST_CASE("Moved and off-thread rebinding captures cannot mutate router ownership", "[input][rebinding]") {
        CaptureFixture fixture;
        auto moved = std::move(*fixture.capture);
        REQUIRE(fixture.capture->Poll(fixture.input.Router(), fixture.owner).status == BindingCaptureStatus::Cancelled);
        REQUIRE(fixture.input.Router().IsContextActive(fixture.owner));
        BindingCaptureResult result;
        std::thread foreign([&] {
            result = moved.Poll(fixture.input.Router(), fixture.owner);
        });
        foreign.join();
        REQUIRE(result.status == BindingCaptureStatus::Cancelled);
        REQUIRE(fixture.input.Router().IsContextActive(fixture.owner));
    }
}  // namespace
