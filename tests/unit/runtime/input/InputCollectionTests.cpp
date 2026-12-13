#include "Horo/Runtime/InputCollection.h"
#include "support/AllocationProbe.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <thread>

namespace Horo::Input {
    namespace {
        struct Fixture final {
            InputRouter router;
            RawInputCollector collector;
            ActionDescriptor action{ActionId{"play.jump"},
                                    ActionValueType::Digital,
                                    InputContextId{"play"},
                                    false,
                                    {{.kind = BindingControlKind::Key, .key = Key::Space}}};
            InputContextToken context = router.PushContext(InputContextId{"play"}, InputContextKind::Gameplay);

            InputActionCollection Port() {
                auto result = router.ActionCollection(context);
                REQUIRE(result.HasValue());
                return std::move(result).Value();
            }

            Fixture() {
                REQUIRE(router.SetActionMap({action}).HasValue());
            }

            InputActionSourceToken Source(const InputActionCollection &port) {
                auto result = port.RegisterSource(std::span{&action, 1});
                REQUIRE(result.HasValue());
                return std::move(result).Value();
            }

            InputCollectionFrame Frame(const InputActionCollection &port, const FrameNumber number) {
                collector.BeginFrame(number);
                auto result = port.Begin(collector.Commit());
                REQUIRE(result.HasValue());
                return std::move(result).Value();
            }
        };

        constexpr std::array pressed{CollectedActionValue{0, 1.0F, 0.0F, true}};
    }  // namespace

    TEST_CASE("Input collected axis observes only committed values for the exact player without consuming edges",
              "[unit][input][collection]") {
        Fixture fixture;
        fixture.action.id = ActionId{"play.xr.move"};
        fixture.action.valueType = ActionValueType::Axis2D;
        fixture.action.defaultBindings.clear();
        REQUIRE(fixture.router.SetActionMap({fixture.action}).HasValue());
        const auto player = fixture.router.ActionCollectionForPlayer(fixture.context, 2).Value();
        const auto other = fixture.router.ActionCollectionForPlayer(fixture.context, 3).Value();
        auto source = fixture.Source(player);
        auto frame = fixture.Frame(player, 1);
        const std::array movement{CollectedActionValue{0, 0.25F, -0.5F, true}};
        REQUIRE(frame.Append(source, movement).HasValue());
        CHECK_FALSE(player.ReadCollectedAxis(fixture.action.id));
        REQUIRE(frame.Commit().HasValue());

        const auto axis = player.ReadCollectedAxis(fixture.action.id);
        REQUIRE(axis);
        CHECK(axis->x == 0.25F);
        CHECK(axis->y == -0.5F);
        CHECK_FALSE(axis->pressed);
        const auto otherAxis = other.ReadCollectedAxis(fixture.action.id);
        REQUIRE(otherAxis);
        CHECK(otherAxis->x == 0.0F);
        CHECK(otherAxis->y == 0.0F);
        CHECK_FALSE(fixture.Port().ReadCollectedAxis(fixture.action.id));
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id, 2).pressed);
        CHECK(player.ReadCollectedAxis(fixture.action.id)->x == axis->x);

        REQUIRE(source.Reset().HasValue());
        CHECK(player.ReadCollectedAxis(fixture.action.id)->x == 0.0F);
    }

    TEST_CASE("Input collected digital state is player-scoped and does not drain its press", "[unit][input][collection]") {
        Fixture fixture;
        const auto player = fixture.router.ActionCollectionForPlayer(fixture.context, 2).Value();
        const auto other = fixture.router.ActionCollectionForPlayer(fixture.context, 3).Value();
        auto source = fixture.Source(player);
        auto frame = fixture.Frame(player, 1);
        REQUIRE(frame.Append(source, pressed).HasValue());
        CHECK_FALSE(player.ReadCollectedButton(fixture.action.id));
        REQUIRE(frame.Commit().HasValue());
        CHECK(player.ReadCollectedButton(fixture.action.id) == true);
        CHECK(other.ReadCollectedButton(fixture.action.id) == false);
        CHECK_FALSE(player.ReadCollectedAxis(fixture.action.id));
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id, 2).pressed);
        REQUIRE(source.Reset().HasValue());
        CHECK(player.ReadCollectedButton(fixture.action.id) == false);
    }

    TEST_CASE("Input reserved source validation retains exact lifetime thread and configuration fences", "[unit][input][collection]") {
        Fixture fixture;
        auto source = fixture.Source(fixture.Port());
        const auto before = Tests::AllocationProbe::Count();
        const auto valid = source.Validate();
        const auto after = Tests::AllocationProbe::Count();
        REQUIRE(valid.HasValue());
        CHECK(before == after);
        bool rejected{};
        std::thread foreign{[&] {
            rejected = source.Validate().HasError();
        }};
        foreign.join();
        CHECK(rejected);
        auto moved = std::move(source);
        CHECK(source.Validate().HasError());
        REQUIRE(moved.Validate().HasValue());
        REQUIRE(fixture.router.SetActionMap({fixture.action}).HasValue());
        CHECK(moved.Validate().HasError());
        REQUIRE(moved.Reset().HasValue());
        CHECK(moved.Validate().HasError());
    }

    TEST_CASE("Input collection rejects expired scoped contexts and accepts retained context owners", "[unit][input][collection]") {
        Fixture fixture;
        const std::array actions{fixture.action};
        SECTION("expired local owner") {
            InputActionCollection expired;
            InputActionSourceToken source;
            {
                auto local = fixture.router.PushContext(fixture.action.context, InputContextKind::Gameplay);
                auto borrowed = fixture.router.ActionCollection(local);
                REQUIRE(borrowed.HasValue());
                expired = borrowed.Value();
                auto registered = expired.RegisterSource(actions);
                REQUIRE(registered.HasValue());
                source = std::move(registered).Value();
                REQUIRE(source.Validate().HasValue());
            }
            CHECK(source.Validate().HasError());
            CHECK(expired.RegisterSource(actions).HasError());
        }
        SECTION("retained fixture owner") {
            auto retained = fixture.Port();
            auto source = retained.RegisterSource(actions);
            REQUIRE(source.HasValue());
            REQUIRE(source.Value().Validate().HasValue());
        }
    }

    TEST_CASE("Input source validation rejects expired router without dereferencing retired storage", "[unit][input][collection]") {
        InputActionSourceToken retained;
        {
            Fixture fixture;
            retained = fixture.Source(fixture.Port());
            REQUIRE(retained.Validate().HasValue());
        }
        CHECK(retained.Validate().HasError());
    }

    TEST_CASE("Collected axes join cancelling physical scales before saturation without allocations", "[unit][input][collection]") {
        const float scale = std::numeric_limits<float>::max();
        const std::array keys{Key::A, Key::B, Key::C, Key::D, Key::F, Key::G, Key::H, Key::I};
        std::vector<InputBinding> bindings;
        for (std::size_t index = 0; index < keys.size(); ++index)
            bindings.push_back({.kind = BindingControlKind::Key,
                                .key = keys[index],
                                .scale = index % 4 < 2 ? scale : -scale,
                                .component = static_cast<std::uint8_t>(index / 4),
                                .deadzoneKind = DeadzoneKind::Radial,
                                .deadzone = 0.0F});
        const ActionDescriptor action{ActionId{"play.look"}, ActionValueType::Axis2D, InputContextId{"play"}, false, std::move(bindings)};
        InputRouter router;
        REQUIRE(router.SetActionMap({action}).HasValue());
        auto context = router.PushContext(action.context, InputContextKind::Gameplay);
        auto port = router.ActionCollection(context);
        REQUIRE(port.HasValue());
        auto source = port.Value().RegisterSource(std::span{&action, 1});
        REQUIRE(source.HasValue());
        RawInputCollector collector;
        collector.BeginFrame(1);
        for (const auto key : keys)
            collector.SetKey(key, true);
        auto begun = port.Value().Begin(collector.Commit());
        REQUIRE(begun.HasValue());
        auto frame = std::move(begun).Value();
        const std::array collected{CollectedActionValue{0, 0.25F, -0.5F, true}};
        REQUIRE(frame.Append(source.Value(), collected).HasValue());
        REQUIRE(frame.Commit().HasValue());
        const auto before = Tests::AllocationProbe::Count();
        const auto evidence = router.ReadActionEvidence(context, action.id);
        const auto after = Tests::AllocationProbe::Count();
        CHECK(before == after);
        CHECK(evidence.status == ActionReadStatus::Resolved);
        CHECK(evidence.value.x == 0.25F);
        CHECK(evidence.value.y == -0.5F);
        CHECK(evidence.value.pressed);
        CHECK(evidence.value.down);
    }

    TEST_CASE("Input collection publishes only at commit and consumes an admitted edge once", "[unit][input][collection]") {
        Fixture fixture;
        auto port = fixture.Port();
        auto source = fixture.Source(port);
        auto frame = fixture.Frame(port, 1);
        const auto &producerFrame = frame;
        REQUIRE(producerFrame.Append(source, pressed).HasValue());
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).down);
        REQUIRE(frame.Commit().HasValue());
        auto first = fixture.router.ReadAction(fixture.context, fixture.action.id);
        CHECK(first.down);
        CHECK(first.pressed);
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).pressed);
        CHECK(producerFrame.Append(source, pressed).HasError());
        CHECK(frame.Commit().HasError());
        auto missing = fixture.Frame(port, 2);
        REQUIRE(missing.Commit().HasValue());
        const auto released = fixture.router.ReadAction(fixture.context, fixture.action.id);
        CHECK_FALSE(released.down);
        CHECK(released.released);
    }

    TEST_CASE("Input collection validation is atomic and cancellation cannot publish or revive values", "[unit][input][collection]") {
        Fixture fixture;
        auto port = fixture.Port();
        auto source = fixture.Source(port);
        auto frame = fixture.Frame(port, 1);
        const std::array invalid{pressed[0], CollectedActionValue{1, 1.0F, 0.0F, true}};
        CHECK(frame.Append(source, invalid).HasError());
        REQUIRE(frame.Append(source, pressed).HasValue());
        REQUIRE(frame.Cancel().HasValue());
        CHECK(frame.Commit().HasError());
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).down);
        auto next = fixture.Frame(port, 2);
        REQUIRE(next.Commit().HasValue());
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).down);
    }

    TEST_CASE("Input collection rejects duplicate and malformed payloads without partial admission", "[unit][input][collection]") {
        Fixture fixture;
        auto port = fixture.Port();
        auto source = fixture.Source(port);
        auto frame = fixture.Frame(port, 1);
        const std::array duplicate{pressed[0], pressed[0]};
        CHECK(frame.Append(source, duplicate).HasError());
        for (const auto value :
             {CollectedActionValue{0, std::numeric_limits<float>::quiet_NaN(), 0, true}, CollectedActionValue{0, 0.5F, 0, true},
              CollectedActionValue{0, 1, 1, true}, CollectedActionValue{0, 1, 0, false}}) {
            CHECK(frame.Append(source, std::span{&value, 1}).HasError());
        }
        REQUIRE(frame.Append(source, pressed).HasValue());
        CHECK(frame.Append(source, pressed).HasError());
        REQUIRE(frame.Commit().HasValue());
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id).pressed);
    }

    TEST_CASE("Input collection missing XR contribution preserves a held keyboard action", "[unit][input][collection]") {
        Fixture fixture;
        auto port = fixture.Port();
        auto source = fixture.Source(port);
        auto first = fixture.Frame(port, 1);
        REQUIRE(first.Append(source, pressed).HasValue());
        REQUIRE(first.Commit().HasValue());
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id).down);
        fixture.collector.BeginFrame(2);
        fixture.collector.SetKey(Key::Space, true);
        auto raw = port.Begin(fixture.collector.Commit());
        REQUIRE(raw.HasValue());
        auto second = std::move(raw).Value();
        REQUIRE(second.Commit().HasValue());
        const auto keyboard = fixture.router.ReadAction(fixture.context, fixture.action.id);
        CHECK(keyboard.down);
        CHECK(keyboard.released);
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).pressed);
        CHECK(keyboard.pressed);
    }

    TEST_CASE("Input collection replacement requires a real neutral commit and preserves release evidence", "[unit][input][collection]") {
        Fixture fixture;
        auto port = fixture.Port();
        auto source = fixture.Source(port);
        auto first = fixture.Frame(port, 1);
        REQUIRE(first.Append(source, pressed).HasValue());
        REQUIRE(first.Commit().HasValue());
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id).down);
        REQUIRE(source.Reset().HasValue());
        CHECK(port.RegisterSource(std::span{&fixture.action, 1}).HasError());
        auto neutral = fixture.Frame(port, 2);
        REQUIRE(neutral.Commit().HasValue());
        auto invalid = fixture.action;
        invalid.context = InputContextId{"foreign"};
        CHECK(port.RegisterSource(std::span{&invalid, 1}).HasError());
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id).released);
        auto replacement = fixture.Source(port);
        auto next = fixture.Frame(port, 3);
        CHECK(next.Append(source, pressed).HasError());
        REQUIRE(next.Append(replacement, pressed).HasValue());
        REQUIRE(next.Commit().HasValue());
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id).pressed);
    }

    TEST_CASE("Retired collected input cannot supply a pending fixed-tick command", "[unit][input][collection]") {
        Fixture fixture;
        auto port = fixture.router.ActionCollectionForPlayer(fixture.context, 2).Value();
        auto source = fixture.Source(port);
        GameplayInputFrameBuilder builder{{}, {}, fixture.action.id, {}};

        auto first = fixture.Frame(port, 1);
        REQUIRE(first.Append(source, pressed).HasValue());
        REQUIRE(first.Commit().HasValue());
        builder.Capture(fixture.router, fixture.context, 2);

        REQUIRE(source.Reset().HasValue());
        auto neutral = fixture.Frame(port, 2);
        REQUIRE(neutral.Commit().HasValue());
        builder.Capture(fixture.router, fixture.context, 2);
        CHECK(builder.Consume(41) == GameplayInputFrame{.tick = 41});

        auto replacement = fixture.Source(port);
        auto fresh = fixture.Frame(port, 3);
        REQUIRE(fresh.Append(replacement, pressed).HasValue());
        REQUIRE(fresh.Commit().HasValue());
        builder.Capture(fixture.router, fixture.context, 2);
        CHECK(builder.Consume(42).jumpPressed);
        CHECK(builder.Consume(43) == GameplayInputFrame{.tick = 43});
    }

    TEST_CASE("Omitting a collected action withdraws only its own pending contribution", "[unit][input][collection]") {
        Fixture fixture;
        const ActionDescriptor interact{ActionId{"play.interact"}, ActionValueType::Digital, InputContextId{"play"}, false, {}};
        const std::array actions{fixture.action, interact};
        REQUIRE(fixture.router.SetActionMap({fixture.action, interact}).HasValue());
        const auto port = fixture.router.ActionCollectionForPlayer(fixture.context, 0).Value();
        auto registered = port.RegisterSource(actions);
        REQUIRE(registered.HasValue());
        auto primary = std::move(registered).Value();
        auto peer = fixture.Source(port);
        GameplayInputFrameBuilder builder{{}, {}, fixture.action.id, interact.id};
        bool peerPressed = false;
        bool keyboardPressed = false;
        SECTION("Only the withdrawn source pressed jump") {}
        SECTION("Both sources pressed jump") {
            peerPressed = true;
        }
        SECTION("The keyboard also pressed jump") {
            keyboardPressed = true;
        }
        const auto begin = [&](const FrameNumber frame, const bool space) {
            fixture.collector.BeginFrame(frame);
            fixture.collector.SetKey(Key::Space, space);
            auto opened = port.Begin(fixture.collector.Commit());
            REQUIRE(opened.HasValue());
            return std::move(opened).Value();
        };
        auto first = begin(1, keyboardPressed);
        constexpr std::array both{pressed.front(), CollectedActionValue{1, 1.0F, 0.0F, true}};
        constexpr std::array released{CollectedActionValue{0, 0.0F, 0.0F, true}};
        REQUIRE(first.Append(primary, both).HasValue());
        REQUIRE(first.Append(peer, peerPressed ? pressed : released).HasValue());
        REQUIRE(first.Commit().HasValue());
        builder.Capture(fixture.router, fixture.context, 0);

        // No tick yet. Primary still supplies interact, but omits jump. An explicit release preserves an earlier tap.
        auto second = begin(2, false);
        constexpr std::array interactReleased{CollectedActionValue{1, 0.0F, 0.0F, true}};
        REQUIRE(second.Append(primary, interactReleased).HasValue());
        REQUIRE(second.Append(peer, released).HasValue());
        REQUIRE(second.Commit().HasValue());
        builder.Capture(fixture.router, fixture.context, 0);
        const auto command = builder.Consume(41);
        CHECK(command.jumpPressed == (peerPressed || keyboardPressed));
        CHECK(command.interactPressed);
        CHECK(builder.Consume(42) == GameplayInputFrame{.tick = 42});
    }

    TEST_CASE("A canceled candidate cannot preserve pre-suspension gameplay commands", "[unit][input][collection]") {
        Fixture fixture;
        const auto port = fixture.Port();
        const auto source = fixture.Source(port);
        GameplayInputFrameBuilder builder{{}, {}, fixture.action.id, {}};
        auto initial = fixture.Frame(port, 1);
        REQUIRE(initial.Append(source, pressed).HasValue());
        REQUIRE(initial.Commit().HasValue());
        builder.Capture(fixture.router, fixture.context);

        fixture.collector.BeginFrame(2);
        const auto &raw = fixture.collector.Commit();
        auto opened = port.Begin(raw);
        REQUIRE(opened.HasValue());
        auto canceled = std::move(opened).Value();
        REQUIRE(canceled.Append(source, pressed).HasValue());
        REQUIRE(canceled.Cancel().HasValue());
        fixture.router.BeginFrame(raw);
        builder.Capture(fixture.router, fixture.context);
        CHECK(builder.Consume(41) == GameplayInputFrame{.tick = 41});
    }

    TEST_CASE("An explicit release still preserves a tap across zero-tick collected frames", "[unit][input][collection]") {
        Fixture fixture;
        const auto port = fixture.Port();
        const auto source = fixture.Source(port);
        GameplayInputFrameBuilder builder{{}, {}, fixture.action.id, {}};
        auto initial = fixture.Frame(port, 1);
        REQUIRE(initial.Append(source, pressed).HasValue());
        REQUIRE(initial.Commit().HasValue());
        builder.Capture(fixture.router, fixture.context);

        auto release = fixture.Frame(port, 2);
        constexpr std::array neutral{CollectedActionValue{0, 0.0F, 0.0F, true}};
        REQUIRE(release.Append(source, neutral).HasValue());
        REQUIRE(release.Commit().HasValue());
        builder.Capture(fixture.router, fixture.context);
        CHECK(builder.Consume(41).jumpPressed);
        CHECK(builder.Consume(42) == GameplayInputFrame{.tick = 42});
    }

    TEST_CASE("Input collection map replacement invalidates borrows and cannot publish an old action index", "[unit][input][collection]") {
        Fixture fixture;
        auto port = fixture.Port();
        auto source = fixture.Source(port);
        auto frame = fixture.Frame(port, 1);
        REQUIRE(frame.Append(source, pressed).HasValue());
        REQUIRE(fixture.router.SetActionMap({fixture.action}).HasValue());
        CHECK(frame.Commit().HasError());
        CHECK(port.Begin(fixture.collector.Commit()).HasError());
        auto current = fixture.Port();
        CHECK(current.RegisterSource(std::span{&fixture.action, 1}).HasError());
        auto neutral = fixture.Frame(current, 2);
        REQUIRE(neutral.Commit().HasValue());
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).down);
        CHECK(current.RegisterSource(std::span{&fixture.action, 1}).HasValue());
    }

    TEST_CASE("Input collection weak borrows reject retired routers and foreign owner threads", "[unit][input][collection]") {
        std::optional<InputActionCollection> retained;
        InputActionSourceToken source;
        {
            Fixture fixture;
            retained = fixture.Port();
            source = fixture.Source(*retained);
            bool rejected = false;
            const auto &raw = fixture.collector.Commit();
            std::thread worker([&] {
                rejected = retained->Begin(raw).HasError();
            });
            worker.join();
            CHECK(rejected);
        }
        RawInputSnapshot raw;
        CHECK(retained->Begin(raw).HasError());
        CHECK(source.Reset().HasError());
    }

    TEST_CASE("Input collection focus and legacy empty-source commits neutralize without frame allocations", "[unit][input][collection]") {
        Fixture fixture;
        auto port = fixture.Port();
        auto source = fixture.Source(port);
        const auto before = Tests::AllocationProbe::Count();
        bool accepted = true;
        for (FrameNumber number = 1; number != 8; ++number) {
            fixture.collector.BeginFrame(number);
            auto candidate = port.Begin(fixture.collector.Commit());
            if (candidate.HasError()) {
                accepted = false;
                break;
            }
            auto frame = std::move(candidate).Value();
            accepted = frame.Append(source, pressed).HasValue() && frame.Commit().HasValue();
            static_cast<void>(fixture.router.ReadAction(fixture.context, fixture.action.id));
        }
        const auto after = Tests::AllocationProbe::Count();
        CHECK(accepted);
        CHECK(after == before);
        fixture.collector.BeginFrame(8);
        fixture.router.BeginFrame(fixture.collector.Commit());
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id).released);
    }

    TEST_CASE("Input collection enforces aggregate source capacity and exact canonical contexts", "[unit][input][collection]") {
        Fixture fixture;
        auto port = fixture.Port();
        std::array<InputActionSourceToken, MaximumCollectedInputSources> sources;
        for (auto &source : sources)
            source = fixture.Source(port);
        CHECK(port.RegisterSource(std::span{&fixture.action, 1}).HasError());
        auto forged = fixture.action;
        forged.context = InputContextId{"foreign"};
        CHECK(port.RegisterSource(std::span{&forged, 1}).HasError());
        REQUIRE(sources[0].Reset().HasValue());
        auto neutral = fixture.Frame(port, 1);
        REQUIRE(neutral.Commit().HasValue());
        CHECK(port.RegisterSource(std::span{&forged, 1}).HasError());
        forged = fixture.action;
        forged.valueType = ActionValueType::Axis1D;
        CHECK(port.RegisterSource(std::span{&forged, 1}).HasError());
        CHECK(port.RegisterSource(std::span{&fixture.action, 1}).HasValue());
    }

    TEST_CASE("Input collection focus and modal gates preserve canonical routing eligibility", "[unit][input][collection]") {
        Fixture fixture;
        auto port = fixture.Port();
        auto source = fixture.Source(port);
        fixture.collector.BeginFrame(1);
        fixture.collector.SetWindowState({.focused = false});
        auto opened = port.Begin(fixture.collector.Commit());
        REQUIRE(opened.HasValue());
        auto frame = std::move(opened).Value();
        REQUIRE(frame.Append(source, pressed).HasValue());
        REQUIRE(frame.Commit().HasValue());
        CHECK_FALSE(port.RoutingEligible());
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).down);
        fixture.collector.BeginFrame(2);
        fixture.collector.SetWindowState({.focused = true});
        auto next = port.Begin(fixture.collector.Commit());
        REQUIRE(next.HasValue());
        auto focused = std::move(next).Value();
        REQUIRE(focused.Append(source, pressed).HasValue());
        REQUIRE(focused.Commit().HasValue());
        CHECK(port.RoutingEligible());
        {
            const auto modal = fixture.router.PushContext(InputContextId{"modal"}, InputContextKind::ModalRoot);
            CHECK_FALSE(port.RoutingEligible());
            CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).down);
        }
        CHECK_FALSE(port.RoutingEligible());
        auto resumed = fixture.Frame(port, 3);
        REQUIRE(resumed.Commit().HasValue());
        CHECK(port.RoutingEligible());
    }

    TEST_CASE("Input collection total action storage rejects overflow without consuming a source slot", "[unit][input][collection]") {
        Fixture fixture;
        std::vector<ActionDescriptor> actions;
        for (std::size_t index = 0; index <= MaximumCollectedInputActions; ++index)
            actions.push_back({ActionId{"action." + std::to_string(index)}, ActionValueType::Digital, fixture.action.context});
        REQUIRE(fixture.router.SetActionMap(actions).HasValue());
        auto port = fixture.Port();
        CHECK(port.RegisterSource(actions).HasError());
        auto registered = port.RegisterSource(std::span{actions}.first(MaximumCollectedInputActions));
        REQUIRE(registered.HasValue());
        auto source = std::move(registered).Value();
        CHECK(port.RegisterSource(std::span{actions}.last(1)).HasError());
        auto frame = fixture.Frame(port, 1);
        const std::array last{CollectedActionValue{255, 1, 0, true}};
        REQUIRE(frame.Append(source, last).HasValue());
        REQUIRE(frame.Commit().HasValue());
        CHECK(fixture.router.ReadAction(fixture.context, actions[255].id).pressed);
    }

    TEST_CASE("Input collection copies only an existing player assignment and rejects its replacement", "[unit][input][collection]") {
        Fixture fixture;
        fixture.collector.BeginFrame(1);
        const auto device = fixture.collector.ConnectGamepad("host-assigned");
        fixture.router.BeginFrame(fixture.collector.Commit());
        const InputRouter &query = fixture.router;
        CHECK(query.ActionCollection(fixture.context, device).HasError());
        REQUIRE(fixture.router.AssignGamepad(2, device));
        auto borrowed = query.ActionCollection(fixture.context, device);
        REQUIRE(borrowed.HasValue());
        auto port = std::move(borrowed).Value();
        const auto firstAssignment = port.ReadPlayerAssignmentRevision();
        REQUIRE(firstAssignment);
        CHECK(*firstAssignment != 0);
        auto source = fixture.Source(port);
        auto frame = fixture.Frame(port, 2);
        REQUIRE(frame.Append(source, pressed).HasValue());
        REQUIRE(frame.Commit().HasValue());
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id, 1).down);
        const auto unfiltered = fixture.router.ReadAction(fixture.context, fixture.action.id);
        CHECK(unfiltered.down);
        CHECK(unfiltered.pressed);
        const auto assigned = fixture.router.ReadAction(fixture.context, fixture.action.id, 2);
        CHECK(assigned.down);
        CHECK_FALSE(assigned.pressed);
        fixture.router.UnassignGamepad(device);
        CHECK(port.Begin(fixture.collector.Commit()).HasError());
        auto current = fixture.Port();
        CHECK_FALSE(current.ReadPlayerAssignmentRevision());
        CHECK_FALSE(port.ReadPlayerAssignmentRevision());
        const auto playerPort = query.ActionCollectionForPlayer(fixture.context, 2);
        REQUIRE(playerPort.HasValue());
        const auto liveRevision = playerPort.Value().ReadPlayerAssignmentRevision();
        REQUIRE(liveRevision);
        CHECK(liveRevision != firstAssignment);
        auto neutral = fixture.Frame(current, 3);
        CHECK(neutral.Append(source, pressed).HasError());
        REQUIRE(neutral.Commit().HasValue());
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id, 2).down);
        REQUIRE(fixture.router.AssignGamepad(2, device));
        const auto reassigned = query.ActionCollection(fixture.context, device);
        REQUIRE(reassigned.HasValue());
        const auto revision = reassigned.Value().ReadPlayerAssignmentRevision();
        REQUIRE(revision);
        CHECK(revision != liveRevision);
        CHECK(playerPort.Value().ReadPlayerAssignmentRevision() == revision);
    }

    TEST_CASE("Input collection destructor cleanup does not allocate under failure injection", "[unit][input][collection]") {
        Fixture fixture;
        auto port = fixture.Port();
        std::optional<InputActionSourceToken> source{fixture.Source(port)};
        std::optional<InputCollectionFrame> frame{fixture.Frame(port, 1)};
        REQUIRE(frame->Append(*source, pressed).HasValue());
        {
            Tests::AllocationProbe::ScopedFailure failNextAllocation;
            frame.reset();
            source.reset();
        }
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).down);
        auto neutral = fixture.Frame(port, 2);
        REQUIRE(neutral.Commit().HasValue());
        CHECK(port.RegisterSource(std::span{&fixture.action, 1}).HasValue());
    }

    TEST_CASE("Input collection foreign-thread destruction cannot mutate or revive the owner cutoff", "[unit][input][collection]") {
        Fixture fixture;
        auto port = fixture.Port();
        auto source = fixture.Source(port);
        auto frame = fixture.Frame(port, 1);
        REQUIRE(frame.Append(source, pressed).HasValue());
        std::thread worker([movedSource = std::move(source), movedFrame = std::move(frame)]() mutable {
            // Both destructors must be non-allocating even when typed explicit calls would fail.
            Tests::AllocationProbe::ScopedFailure failNextAllocation;
            movedSource = InputActionSourceToken{};
            movedFrame = InputCollectionFrame{};
        });
        worker.join();
        CHECK(port.Begin(fixture.collector.Commit()).HasError());
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).down);
        fixture.collector.BeginFrame(2);
        fixture.router.BeginFrame(fixture.collector.Commit());
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).down);
    }

    TEST_CASE("Input collection leaves physical-only independent action edges unchanged", "[unit][input][collection]") {
        Fixture fixture;
        fixture.action.defaultBindings.push_back({.kind = BindingControlKind::Key, .key = Key::Enter});
        REQUIRE(fixture.router.SetActionMap({fixture.action}).HasValue());
        fixture.collector.BeginFrame(1);
        fixture.collector.SetKey(Key::Space, true);
        fixture.collector.SetKey(Key::Enter, true);
        fixture.router.BeginFrame(fixture.collector.Commit());
        const auto pressedBoth = fixture.router.ReadAction(fixture.context, fixture.action.id);
        CHECK(pressedBoth.down);
        CHECK(pressedBoth.pressed);
        CHECK_FALSE(pressedBoth.released);
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).pressed);
        fixture.collector.BeginFrame(2);
        fixture.collector.SetKey(Key::Space, false);
        fixture.router.BeginFrame(fixture.collector.Commit());
        const auto oneReleased = fixture.router.ReadAction(fixture.context, fixture.action.id);
        CHECK(oneReleased.down);
        CHECK_FALSE(oneReleased.pressed);
        CHECK(oneReleased.released);
    }

}  // namespace Horo::Input
