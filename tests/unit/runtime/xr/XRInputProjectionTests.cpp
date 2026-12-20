#include "Horo/XR/XRErrors.h"
#include "Horo/XR/XRInputProjection.h"
#include "support/TypedIdentityTestSupport.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace Horo::XR {
    namespace {
        struct ProjectionFixture final {
            Input::InputRouter router;
            Input::RawInputCollector collector;
            Input::ActionDescriptor action{Input::ActionId{"select"}, Input::ActionValueType::Digital, Input::InputContextId{"play"}};
            Input::InputContextToken context = router.PushContext(Input::InputContextId{"play"}, Input::InputContextKind::Gameplay);
            XRSessionId session{{Tests::IdentityValue<XRRuntimeGeneration>(1), {2, 1}}, {3, 1}};
            XRWorldOriginRevision origin = Tests::IdentityValue<XRWorldOriginRevision>(1);
            XRTrackingSnapshotRevision revision = Tests::IdentityValue<XRTrackingSnapshotRevision>(1);
            XRTrackingFocusState focus = XRTrackingFocusState::Focused;
            XRTrackingVisibilityState visibility = XRTrackingVisibilityState::Visible;
            XRResolvedActionBindings bindings{1,
                                              {{.action = action.id,
                                                .context = action.context,
                                                .valueType = action.valueType,
                                                .set = {1},
                                                .role = XRTrackedDeviceRole::LeftController,
                                                .profile = {1},
                                                .control = {1}}}};
            XRTrackedDeviceRecord device{.id = {session, {1, 1}},
                                         .role = XRTrackedDeviceRole::LeftController,
                                         .state = XRTrackedDeviceState::TrackingLost};

            ProjectionFixture() {
                REQUIRE(router.SetActionMap({action}).HasValue());
                device.capabilities.values[static_cast<std::size_t>(XRTrackedDeviceCapability::GripPose)] = true;
            }

            Input::InputActionCollection Port() {
                auto port = router.ActionCollection(context);
                REQUIRE(port.HasValue());
                return std::move(port).Value();
            }

            /** @brief Cold-owns each large immutable snapshot off-stack; native Append still borrows the same value.
             * @param binding Exact authored snapshot binding revision. @return Cold-owned real immutable snapshot. */
            std::unique_ptr<XRTrackingSnapshot> Snapshot(const std::uint64_t binding = 4) const {
                const std::array actions{XRTrackedActionRecord{device.id, 0, XRTrackedActionKind::Boolean, true, 1, 0}};
                return SnapshotWithActions(actions, binding);
            }

            /** @brief Builds an immutable snapshot with exact action evidence for the supplied devices or the fixture controller. */
            std::unique_ptr<XRTrackingSnapshot> SnapshotWithActions(std::span<const XRTrackedActionRecord> actions,
                                                                    const std::uint64_t binding = 4,
                                                                    std::span<const XRTrackedDeviceRecord> devices = {}) const {
                if (devices.empty())
                    devices = std::span{&device, 1};
                auto value = XRTrackingSnapshot::Create({.session = session,
                                                         .revision = revision,
                                                         .sequence = 1,
                                                         .sampledAt = Tests::IdentityValue<XRRuntimeTime>(100),
                                                         .worldOriginRevision = origin,
                                                         .focus = focus,
                                                         .visibility = visibility,
                                                         .state = XRTrackingState::Active,
                                                         .limits = {.maximumDevices = 2, .maximumPoses = 1, .maximumActions = 2},
                                                         .devices = devices,
                                                         .bindingRevision = binding,
                                                         .actions = actions},
                                                        session, origin);
                REQUIRE(value.HasValue());
                return std::make_unique<XRTrackingSnapshot>(std::move(value).Value());
            }

            void CommitProjection(const Input::FrameNumber number, const Input::InputActionCollection &collection,
                                  const XRInputProjection &projection) {
                collector.BeginFrame(number);
                auto opened = collection.Begin(collector.Commit());
                REQUIRE(opened.HasValue());
                auto frame = std::move(opened).Value();
                REQUIRE(projection.Append(*Snapshot(), session, revision, origin, 4, frame).HasValue());
                REQUIRE(frame.Commit().HasValue());
            }
        };
    }  // namespace

    TEST_CASE("XR scalar projection joins the existing Input cutoff without pose tracking or a second commit", "[unit][xr][input]") {
        ProjectionFixture fixture;
        auto port = fixture.Port();
        auto created = XRInputProjection::Create(port, fixture.session, fixture.bindings, 4);
        REQUIRE(created.HasValue());
        auto projection = std::move(created).Value();
        fixture.collector.BeginFrame(1);
        auto opened = port.Begin(fixture.collector.Commit());
        REQUIRE(opened.HasValue());
        auto frame = std::move(opened).Value();
        const auto snapshot = fixture.Snapshot();
        REQUIRE(projection.Append(*snapshot, fixture.session, fixture.revision, fixture.origin, 4, frame).HasValue());
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).down);
        REQUIRE(frame.Commit().HasValue());
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id).pressed);
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).pressed);
    }

    TEST_CASE("Abandoned XR cutoffs never reach fixed ticks or consume the next committed press", "[unit][xr][input]") {
        ProjectionFixture fixture;
        const auto port = fixture.Port();
        auto created = XRInputProjection::Create(port, fixture.session, fixture.bindings, 4);
        REQUIRE(created.HasValue());
        const auto projection = std::move(created).Value();
        Input::GameplayInputFrameBuilder commands{{}, {}, fixture.action.id, {}};
        {
            fixture.collector.BeginFrame(1);
            auto opened = port.Begin(fixture.collector.Commit());
            REQUIRE(opened.HasValue());
            auto frame = std::move(opened).Value();
            REQUIRE(projection.Append(*fixture.Snapshot(), fixture.session, fixture.revision, fixture.origin, 4, frame).HasValue());
        }

        fixture.collector.BeginFrame(2);
        fixture.router.BeginFrame(fixture.collector.Commit());
        commands.Capture(fixture.router, fixture.context);
        CHECK(commands.Consume(41) == Input::GameplayInputFrame{.tick = 41});
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).down);
        fixture.CommitProjection(3, port, projection);
        commands.Capture(fixture.router, fixture.context);
        CHECK(commands.Consume(42).jumpPressed);
        CHECK(commands.Consume(43) == Input::GameplayInputFrame{.tick = 43});
    }

    TEST_CASE("XR projection rejects ambiguous or incomplete bindings before registering the source", "[unit][xr][input]") {
        ProjectionFixture fixture;
        const Input::ActionDescriptor first{Input::ActionId{"accept"}, Input::ActionValueType::Digital, fixture.action.context};
        const auto limit = XRActionBindingLimits::MaximumNameBytes;
        const Input::ActionDescriptor last{Input::ActionId{std::string(limit, 'z')}, first.valueType, first.context};
        const Input::ActionDescriptor oversized{Input::ActionId{std::string(limit + 1, 'z')}, first.valueType, first.context};
        REQUIRE(fixture.router.SetActionMap({first, last, oversized}).HasValue());
        const auto port = fixture.Port();
        XRResolvedActionBindings plan{1,
                                      {{first.id, first.context, first.valueType, {1}, fixture.device.role, {1}, {1}},
                                       {last.id, last.context, last.valueType, {1}, fixture.device.role, {1}, {2}}}};
        auto invalid = plan;
        SECTION("same-kind bindings in reverse order would route a press to a different action") {
            std::swap(invalid.bindings.front(), invalid.bindings.back());
        }
        SECTION("duplicate semantic action") {
            invalid.bindings.back().action = first.id;
        }
        SECTION("registered action name exceeds the XR schema limit") {
            invalid.bindings.back().action = oversized.id;
        }
        SECTION("malformed UTF-8 cannot reach the Input registry through a direct plan") {
            invalid.bindings.back().action = Input::ActionId{"z\xc3"};
        }
        SECTION("missing action set") {
            invalid.bindings.back().set = {};
        }
        SECTION("missing resolved profile") {
            invalid.bindings.back().profile = {};
        }
        SECTION("missing physical control") {
            invalid.bindings.back().control = {};
        }
        SECTION("fallback and direct bindings claim the same physical control") {
            auto &collision = invalid.bindings.back();
            collision.profile = {2};
            collision.fallback = true;
            collision.control = invalid.bindings.front().control;
        }
        const auto rejected = XRInputProjection::Prepare(port, invalid);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == XRErrors::TrackingSnapshotInvalid.code.Value());

        const auto valid = XRInputProjection::Create(port, fixture.session, plan, 4);
        REQUIRE(valid.HasValue());
        fixture.CommitProjection(1, port, valid.Value());
        CHECK(fixture.router.ReadAction(fixture.context, first.id).pressed);
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, last.id).down);
    }

    TEST_CASE("XR projection enforces distinct identity budgets before reserving input", "[unit][xr][input]") {
        ProjectionFixture fixture;
        constexpr auto sets = XRActionBindingLimits::MaximumSets;
        constexpr auto profiles = XRActionBindingLimits::MaximumProfiles;
        std::vector<Input::ActionDescriptor> actions;
        XRResolvedActionBindings plan{1, {}};
        for (std::uint32_t index = 0; index < profiles + 1; ++index) {
            const Input::ActionId id{"action" + std::to_string(1000 + index)};
            actions.push_back({id, fixture.action.valueType, fixture.action.context});
            plan.bindings.push_back({id,
                                     fixture.action.context,
                                     fixture.action.valueType,
                                     {static_cast<std::uint32_t>(index % sets + 1)},
                                     fixture.device.role,
                                     {static_cast<std::uint32_t>(index % profiles + 1)},
                                     {index + 1}});
        }
        REQUIRE(fixture.router.SetActionMap(actions).HasValue());
        const auto port = fixture.Port();
        auto invalid = plan;
        SECTION("one set beyond capacity") {
            invalid.bindings.back().set = {sets + 1};
        }
        SECTION("one profile beyond capacity") {
            invalid.bindings.back().profile = {profiles + 1};
        }
        const auto rejected = XRInputProjection::Prepare(port, invalid);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == XRErrors::CapacityExceeded.code.Value());
        REQUIRE(XRInputProjection::Prepare(port, plan).HasValue());
    }

    TEST_CASE("XR analog plans require a controller role before reserving an Input source", "[unit][xr][input]") {
        ProjectionFixture fixture;
        const Input::ActionDescriptor stick{Input::ActionId{"stick"}, Input::ActionValueType::Axis2D, fixture.action.context};
        const Input::ActionDescriptor trigger{Input::ActionId{"trigger"}, Input::ActionValueType::Axis1D, fixture.action.context};
        REQUIRE(fixture.router.SetActionMap({stick, trigger}).HasValue());
        const auto assigned = fixture.router.ActionCollectionForPlayer(fixture.context, Input::PlayerId{7});
        REQUIRE(assigned.HasValue());
        const auto &port = assigned.Value();
        SECTION("left controller") {}
        SECTION("right controller") {
            fixture.device.role = XRTrackedDeviceRole::RightController;
        }
        XRResolvedActionBindings plan{1,
                                      {{stick.id, stick.context, stick.valueType, {1}, fixture.device.role, {1}, {1}},
                                       {trigger.id, trigger.context, trigger.valueType, {1}, fixture.device.role, {1}, {2}}}};
        for (const auto role : {XRTrackedDeviceRole::Head, XRTrackedDeviceRole::GenericTracker, XRTrackedDeviceRole::LeftHand,
                                XRTrackedDeviceRole::RightHand}) {
            CAPTURE(role);
            plan.bindings.back().role = role;
            const auto rejected = XRInputProjection::Prepare(port, plan);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == XRErrors::OperationUnsupported.code.Value());
        }
        plan.bindings.back().role = fixture.device.role;
        const auto projection = XRInputProjection::Create(port, fixture.session, plan, 4);
        REQUIRE(projection.HasValue());
        const std::array actions{XRTrackedActionRecord{fixture.device.id, 0, XRTrackedActionKind::Vector2, true, -1.0F, 0.5F},
                                 XRTrackedActionRecord{fixture.device.id, 1, XRTrackedActionKind::Scalar, true, 0.75F, 0}};
        const auto snapshot = fixture.SnapshotWithActions(actions);
        fixture.collector.BeginFrame(1);
        auto opened = port.Begin(fixture.collector.Commit());
        REQUIRE(opened.HasValue());
        auto frame = std::move(opened).Value();
        REQUIRE(projection.Value().Append(*snapshot, fixture.session, fixture.revision, fixture.origin, 4, frame).HasValue());
        REQUIRE(frame.Commit().HasValue());
        const auto movement = port.ReadCollectedAxis(stick.id);
        const auto pressure = port.ReadCollectedAxis(trigger.id);
        REQUIRE(movement.has_value());
        REQUIRE(pressure.has_value());
        CHECK(movement->x == -1.0F);
        CHECK(movement->y == 0.5F);
        CHECK(pressure->x == 0.75F);
        CHECK(pressure->y == 0.0F);
    }

    TEST_CASE("XR projection refuses stale plan and session provenance before any Input candidate escapes", "[unit][xr][input]") {
        ProjectionFixture fixture;
        auto port = fixture.Port();
        auto created = XRInputProjection::Create(port, fixture.session, fixture.bindings, 4);
        REQUIRE(created.HasValue());
        auto projection = std::move(created).Value();
        auto opened = port.Begin(fixture.collector.Commit());
        REQUIRE(opened.HasValue());
        auto frame = std::move(opened).Value();
        CHECK(projection.Append(*fixture.Snapshot(5), fixture.session, fixture.revision, fixture.origin, 4, frame).HasError());
        auto replaced = fixture.session;
        ++replaced.slot.generation;
        CHECK(projection.Append(*fixture.Snapshot(), replaced, fixture.revision, fixture.origin, 4, frame).HasError());
        CHECK(projection.Append(*fixture.Snapshot(), fixture.session, fixture.revision, fixture.origin, 5, frame).HasError());
        REQUIRE(frame.Commit().HasValue());
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).down);
    }

    TEST_CASE("An out-of-plan XR action cannot publish an earlier valid action in the same cutoff", "[unit][xr][input]") {
        ProjectionFixture fixture;
        auto port = fixture.Port();
        auto created = XRInputProjection::Create(port, fixture.session, fixture.bindings, 4);
        REQUIRE(created.HasValue());
        const auto projection = std::move(created).Value();
        fixture.collector.BeginFrame(1);
        auto opened = port.Begin(fixture.collector.Commit());
        REQUIRE(opened.HasValue());
        auto frame = std::move(opened).Value();
        const std::array actions{XRTrackedActionRecord{fixture.device.id, 0, XRTrackedActionKind::Boolean, true, 1, 0},
                                 XRTrackedActionRecord{fixture.device.id, 1, XRTrackedActionKind::Scalar, true, 0.5F, 0}};
        const auto snapshot = fixture.SnapshotWithActions(actions);
        const auto rejected = projection.Append(*snapshot, fixture.session, fixture.revision, fixture.origin, 4, frame);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == XRErrors::TrackingSnapshotInvalid.code.Value());
        REQUIRE(frame.Commit().HasValue());
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).down);

        fixture.CommitProjection(2, port, projection);
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id).pressed);
    }

    TEST_CASE("XR projection rejects a gamepad retired in the current Input cutoff", "[unit][xr][input]") {
        ProjectionFixture fixture;
        constexpr Input::PlayerId player = 7;
        fixture.collector.BeginFrame(1);
        const auto device = fixture.collector.ConnectGamepad("host-assigned");
        fixture.router.BeginFrame(fixture.collector.Commit());
        REQUIRE(fixture.router.AssignGamepad(player, device));
        const auto assigned = fixture.router.ActionCollection(fixture.context, device);
        REQUIRE(assigned.HasValue());
        const auto projection = XRInputProjection::Create(assigned.Value(), fixture.session, fixture.bindings, 4);
        REQUIRE(projection.HasValue());
        fixture.CommitProjection(2, assigned.Value(), projection.Value());
        REQUIRE(fixture.router.ReadAction(fixture.context, fixture.action.id, player).down);

        fixture.collector.BeginFrame(3);
        REQUIRE(fixture.collector.DisconnectGamepad(device));
        SECTION("disconnect") {}
        SECTION("another generation reuses the same slot before commit") {
            const auto replacement = fixture.collector.ConnectGamepad("replacement");
            REQUIRE(replacement.slot == device.slot);
            REQUIRE(replacement != device);
        }
        const auto playerPort = fixture.router.ActionCollectionForPlayer(fixture.context, player);
        REQUIRE(playerPort.HasValue());
        auto opened = playerPort.Value().Begin(fixture.collector.Commit());
        REQUIRE(opened.HasValue());
        auto frame = std::move(opened).Value();
        const auto snapshot = fixture.Snapshot();
        const auto rejected = projection.Value().Append(*snapshot, fixture.session, fixture.revision, fixture.origin, 4, frame);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == "input.collection.stale");
        REQUIRE(frame.Commit().HasValue());
        const auto released = fixture.router.ReadAction(fixture.context, fixture.action.id, player);
        CHECK(released.released);
        CHECK_FALSE(released.down);
        CHECK_FALSE(fixture.router.PlayerForGamepad(device));

        auto independent = XRInputProjection::Create(playerPort.Value(), fixture.session, fixture.bindings, 4);
        REQUIRE(independent.HasValue());
        fixture.CommitProjection(4, playerPort.Value(), independent.Value());
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id, player).pressed);
    }

    TEST_CASE("Assigned XR actions remain with the exact host player and context through replacement", "[unit][xr][input]") {
        ProjectionFixture fixture;
        constexpr Input::PlayerId headsetPlayer = 7;
        constexpr Input::PlayerId otherPlayer = 2;
        Input::GameplayInputFrameBuilder headsetCommands{{}, {}, fixture.action.id, {}};
        Input::GameplayInputFrameBuilder replacementCommands{{}, {}, fixture.action.id, {}};
        fixture.router.AssignKeyboardMouse(otherPlayer);
        auto assigned = fixture.router.ActionCollectionForPlayer(fixture.context, headsetPlayer);
        REQUIRE(assigned.HasValue());
        const auto port = std::move(assigned).Value();
        auto created = XRInputProjection::Create(port, fixture.session, fixture.bindings, 4);
        REQUIRE(created.HasValue());
        auto projection = std::move(created).Value();
        fixture.CommitProjection(1, port, projection);
        {
            // Same authored category does not grant a different context incarnation this player's live press.
            auto foreign = fixture.router.PushContext(fixture.action.context, Input::InputContextKind::Gameplay);
            CHECK_FALSE(fixture.router.ReadAction(foreign, fixture.action.id, headsetPlayer).down);
        }
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id, otherPlayer).down);
        headsetCommands.Capture(fixture.router, fixture.context, headsetPlayer);
        CHECK(fixture.router.PlayerForKeyboardMouse() == otherPlayer);
        fixture.router.AssignKeyboardMouse(Input::PlayerId{4});
        fixture.CommitProjection(2, port, projection);
        headsetCommands.Capture(fixture.router, fixture.context, headsetPlayer);
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id, headsetPlayer).down);
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id, Input::PlayerId{4}).down);

        REQUIRE(projection.Reset().HasValue());
        const auto replacementPort = fixture.router.ActionCollectionForPlayer(fixture.context, otherPlayer);
        REQUIRE(replacementPort.HasValue());
        CHECK(XRInputProjection::Create(replacementPort.Value(), fixture.session, fixture.bindings, 4).HasError());
        fixture.collector.BeginFrame(3);
        fixture.router.BeginFrame(fixture.collector.Commit());
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id, headsetPlayer).released);
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id, otherPlayer).released);
        headsetCommands.Capture(fixture.router, fixture.context, headsetPlayer);
        CHECK(headsetCommands.Consume(41) == Input::GameplayInputFrame{.tick = 41});

        auto replacement = XRInputProjection::Create(replacementPort.Value(), fixture.session, fixture.bindings, 4);
        REQUIRE(replacement.HasValue());
        fixture.CommitProjection(4, replacementPort.Value(), replacement.Value());
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id, headsetPlayer).down);
        replacementCommands.Capture(fixture.router, fixture.context, otherPlayer);
        CHECK(replacementCommands.Consume(42).jumpPressed);
        CHECK(replacementCommands.Consume(43) == Input::GameplayInputFrame{.tick = 43});
    }

    TEST_CASE("XR projection retirement before gameplay capture revokes held and queued actions", "[unit][xr][input]") {
        ProjectionFixture fixture;
        constexpr Input::PlayerId player = 7;
        auto assigned = fixture.router.ActionCollectionForPlayer(fixture.context, player);
        REQUIRE(assigned.HasValue());
        const auto port = std::move(assigned).Value();
        auto created = XRInputProjection::Create(port, fixture.session, fixture.bindings, 4);
        REQUIRE(created.HasValue());
        auto projection = std::move(created).Value();
        Input::GameplayInputFrameBuilder commands{{}, {}, fixture.action.id, {}};

        SECTION("new press") {
            fixture.CommitProjection(1, port, projection);
        }
        SECTION("pending press from a frame with no simulation tick") {
            fixture.CommitProjection(1, port, projection);
            commands.Capture(fixture.router, fixture.context, player);
            fixture.CommitProjection(2, port, projection);
        }

        REQUIRE(port.ReadCollectedButton(fixture.action.id) == true);
        REQUIRE(projection.Reset().HasValue());
        CHECK(port.ReadCollectedButton(fixture.action.id) == false);
        commands.Capture(fixture.router, fixture.context, player);
        CHECK(commands.Consume(41) == Input::GameplayInputFrame{.tick = 41});
        const auto revoked = fixture.router.ReadAction(fixture.context, fixture.action.id, player);
        CHECK_FALSE(revoked.down);
        CHECK_FALSE(revoked.released);

        fixture.collector.BeginFrame(3);
        fixture.router.BeginFrame(fixture.collector.Commit());
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id, player).released);
    }

    TEST_CASE("XR controller disconnect withdraws a queued press while a normal release preserves it", "[unit][xr][input]") {
        ProjectionFixture fixture;
        const auto port = fixture.Port();
        auto created = XRInputProjection::Create(port, fixture.session, fixture.bindings, 4);
        REQUIRE(created.HasValue());
        const auto projection = std::move(created).Value();
        Input::GameplayInputFrameBuilder commands{{}, {}, fixture.action.id, {}};
        fixture.CommitProjection(1, port, projection);
        commands.Capture(fixture.router, fixture.context);

        SECTION("active control reports a release") {}
        SECTION("disconnected controller reports an inactive control") {
            fixture.device.state = XRTrackedDeviceState::Disconnected;
        }
        const bool active = fixture.device.state != XRTrackedDeviceState::Disconnected;
        const std::array actions{XRTrackedActionRecord{fixture.device.id, 0, XRTrackedActionKind::Boolean, active, 0, 0}};
        fixture.collector.BeginFrame(2);
        auto opened = port.Begin(fixture.collector.Commit());
        REQUIRE(opened.HasValue());
        auto frame = std::move(opened).Value();
        const auto snapshot = fixture.SnapshotWithActions(actions);
        REQUIRE(projection.Append(*snapshot, fixture.session, fixture.revision, fixture.origin, 4, frame).HasValue());
        REQUIRE(frame.Commit().HasValue());
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id).released);
        commands.Capture(fixture.router, fixture.context);
        CHECK(commands.Consume(41).jumpPressed == active);

        if (!active) {
            ++fixture.device.id.slot.generation;
            fixture.device.state = XRTrackedDeviceState::TrackingLost;
        }
        fixture.CommitProjection(3, port, projection);
        commands.Capture(fixture.router, fixture.context);
        CHECK(commands.Consume(42).jumpPressed);
        CHECK(commands.Consume(43) == Input::GameplayInputFrame{.tick = 43});
    }

    TEST_CASE("XR loss withdraws only unavailable presses in a shared projection", "[unit][xr][input]") {
        ProjectionFixture fixture;
        const Input::ActionDescriptor jump{Input::ActionId{"jump"}, Input::ActionValueType::Digital, fixture.action.context};
        const Input::ActionDescriptor interact{Input::ActionId{"interact"}, Input::ActionValueType::Digital, fixture.action.context};
        REQUIRE(fixture.router.SetActionMap({interact, jump}).HasValue());
        const auto port = fixture.Port();
        std::array devices{fixture.device, fixture.device};
        devices[1].id.slot.index = 2;
        devices[1].role = XRTrackedDeviceRole::RightController;
        const XRResolvedActionBindings plan{1,
                                            {{interact.id, interact.context, interact.valueType, {1}, devices[1].role, {1}, {1}},
                                             {jump.id, jump.context, jump.valueType, {1}, devices[0].role, {1}, {2}}}};
        const auto projection = XRInputProjection::Create(port, fixture.session, plan, 4);
        REQUIRE(projection.HasValue());
        Input::GameplayInputFrameBuilder commands{{}, {}, jump.id, interact.id};
        std::array actions{XRTrackedActionRecord{devices[1].id, 0, XRTrackedActionKind::Boolean, true, 1, 0},
                           XRTrackedActionRecord{devices[0].id, 1, XRTrackedActionKind::Boolean, true, 1, 0}};
        const auto capture = [&](Input::FrameNumber number) {
            const auto snapshot = fixture.SnapshotWithActions(actions, 4, devices);
            fixture.collector.BeginFrame(number);
            auto opened = port.Begin(fixture.collector.Commit());
            REQUIRE(opened.HasValue());
            auto frame = std::move(opened).Value();
            REQUIRE(projection.Value().Append(*snapshot, fixture.session, fixture.revision, fixture.origin, 4, frame).HasValue());
            REQUIRE(frame.Commit().HasValue());
            commands.Capture(fixture.router, fixture.context);
        };
        devices[0].state = devices[1].state = XRTrackedDeviceState::Tracked;
        capture(1);
        SECTION("left controller disconnects") {
            devices[0].state = XRTrackedDeviceState::Disconnected;
        }
        SECTION("left controller loses tracking and its action becomes unavailable") {
            devices[0].state = XRTrackedDeviceState::TrackingLost;
        }
        SECTION("XR loses focus while the host window remains focused") {
            fixture.focus = XRTrackingFocusState::Unfocused;
            actions[0].active = false;
        }
        SECTION("XR becomes hidden before gameplay capture") {
            fixture.visibility = XRTrackingVisibilityState::Hidden;
            actions[0].active = false;
        }
        actions[1].active = false;
        actions[1].x = 0;
        actions[0].x = 0;
        capture(2);

        const auto tick = commands.Consume(41);
        CHECK_FALSE(tick.jumpPressed);
        CHECK(tick.interactPressed == actions[0].active);
        CHECK(commands.Consume(42) == Input::GameplayInputFrame{.tick = 42});
    }

    TEST_CASE("XR suspension drops pending commands and recovery uses the same source", "[unit][xr][input]") {
        ProjectionFixture fixture;
        const auto port = fixture.Port();
        auto created = XRInputProjection::Create(port, fixture.session, fixture.bindings, 4);
        REQUIRE(created.HasValue());
        const auto projection = std::move(created).Value();
        Input::GameplayInputFrameBuilder commands{{}, {}, fixture.action.id, {}};

        fixture.CommitProjection(1, port, projection);
        commands.Capture(fixture.router, fixture.context);
        fixture.collector.BeginFrame(2);
        fixture.router.BeginFrame(fixture.collector.Commit());  // Host suspension commits raw input without XR samples.
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id).released);
        commands.Capture(fixture.router, fixture.context);
        CHECK(commands.Consume(41) == Input::GameplayInputFrame{.tick = 41});

        fixture.CommitProjection(3, port, projection);
        commands.Capture(fixture.router, fixture.context);
        CHECK(commands.Consume(42).jumpPressed);
        CHECK(commands.Consume(43) == Input::GameplayInputFrame{.tick = 43});
    }

    TEST_CASE("Rejected XR retirement leaves the bound projection usable on its owner thread", "[unit][xr][input]") {
        ProjectionFixture fixture;
        const auto port = fixture.Port();
        auto created = XRInputProjection::Create(port, fixture.session, fixture.bindings, 4);
        REQUIRE(created.HasValue());
        auto projection = std::move(created).Value();
        bool rejected = false;
        std::jthread worker{[&projection, &rejected] {
            const auto result = projection.Reset();
            rejected = result.HasError() && result.ErrorValue().code.Value() == "input.collection.wrong_thread";
        }};
        worker.join();
        REQUIRE(rejected);
        fixture.CommitProjection(1, port, projection);
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id).pressed);
        REQUIRE(projection.Reset().HasValue());
    }

    TEST_CASE("XR input preparation binds its same reservation only after canonical session issuance", "[unit][xr][input]") {
        ProjectionFixture fixture;
        auto port = fixture.Port();
        auto reserved = XRInputProjection::Prepare(port, fixture.bindings);
        REQUIRE(reserved.HasValue());
        auto projection = std::move(reserved).Value();
        auto opened = port.Begin(fixture.collector.Commit());
        REQUIRE(opened.HasValue());
        auto frame = std::move(opened).Value();
        CHECK(projection.Append(*fixture.Snapshot(), fixture.session, fixture.revision, fixture.origin, 4, frame).HasError());
        CHECK(projection.Bind({}, 4).HasError());
        CHECK(projection.Bind(fixture.session, 0).HasError());
        REQUIRE(projection.Bind(fixture.session, 4).HasValue());
        auto foreign = fixture.session;
        ++foreign.slot.generation;
        CHECK(projection.Bind(foreign, 5).HasError());
        CHECK(projection.Bind(fixture.session, 4).HasError());
        REQUIRE(projection.Append(*fixture.Snapshot(), fixture.session, fixture.revision, fixture.origin, 4, frame).HasValue());
        REQUIRE(frame.Commit().HasValue());
        CHECK(fixture.router.ReadAction(fixture.context, fixture.action.id).pressed);
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).pressed);
    }

    TEST_CASE("Input can refresh only the exact issued player port and still requires a neutral cutoff", "[unit][xr][input]") {
        ProjectionFixture fixture;
        auto assigned = fixture.router.ActionCollectionForPlayer(fixture.context, Input::PlayerId{7});
        REQUIRE(assigned.HasValue());
        auto port = std::move(assigned).Value();
        const auto stale = port;
        const auto old = XRInputProjection::Create(port, fixture.session, fixture.bindings, 4);
        REQUIRE(old.HasValue());
        REQUIRE_FALSE(fixture.router.RefreshPlayerActionCollection(port).Value());

        Input::InputRouter foreign;
        CHECK(foreign.RefreshPlayerActionCollection(port).HasError());
        REQUIRE(fixture.router.SetActionMap({fixture.action}).HasValue());
        REQUIRE(fixture.router.RefreshPlayerActionCollection(port).Value());
        CHECK(stale.Begin(fixture.collector.Commit()).HasError());
        CHECK(XRInputProjection::Create(port, fixture.session, fixture.bindings, 4).HasError());
        fixture.router.BeginFrame(fixture.collector.Commit());
        CHECK(XRInputProjection::Create(port, fixture.session, fixture.bindings, 4).HasValue());

        fixture.context = {};
        CHECK(fixture.router.RefreshPlayerActionCollection(port).HasError());
    }

    TEST_CASE("XR input bind cannot revive a reservation revoked during native preparation", "[unit][xr][input]") {
        ProjectionFixture fixture;
        auto prepared = XRInputProjection::Prepare(fixture.Port(), fixture.bindings);
        REQUIRE(prepared.HasValue());
        auto projection = std::move(prepared).Value();
        REQUIRE(fixture.router.SetActionMap({fixture.action}).HasValue());
        CHECK(projection.Bind(fixture.session, 4).HasError());
        CHECK_FALSE(fixture.router.ReadAction(fixture.context, fixture.action.id).down);
        REQUIRE(projection.Reset().HasValue());
        fixture.router.BeginFrame(fixture.collector.Commit());  // Actual neutral commit, not a registration-only reset.
        auto replacement = XRInputProjection::Create(fixture.Port(), fixture.session, fixture.bindings, 4);
        REQUIRE(replacement.HasValue());
    }

    TEST_CASE("XR cancelled preparation releases exactly one registration after a real neutral commit", "[unit][xr][input]") {
        ProjectionFixture fixture;
        auto port = fixture.Port();
        auto prepared = XRInputProjection::Prepare(port, fixture.bindings);
        REQUIRE(prepared.HasValue());
        auto projection = std::move(prepared).Value();
        std::array<std::optional<Input::InputActionSourceToken>, Input::MaximumCollectedInputSources - 1> retained;
        for (auto &slot : retained) {
            auto source = port.RegisterSource(std::span{&fixture.action, 1});
            REQUIRE(source.HasValue());
            slot.emplace(std::move(source).Value());
        }
        REQUIRE(projection.Reset().HasValue());
        REQUIRE(projection.Reset().HasValue());
        CHECK(projection.Bind(fixture.session, 4).HasError());
        CHECK(XRInputProjection::Prepare(port, fixture.bindings).HasError());
        fixture.router.BeginFrame(fixture.collector.Commit());
        auto replacement = XRInputProjection::Create(port, fixture.session, fixture.bindings, 4);
        REQUIRE(replacement.HasValue());
        CHECK(port.RegisterSource(std::span{&fixture.action, 1}).HasError());
    }

    TEST_CASE("XR atomic Create rejects zero binding revision before reserving a source", "[unit][xr][input]") {
        ProjectionFixture fixture;
        auto port = fixture.Port();
        CHECK(XRInputProjection::Create(port, fixture.session, fixture.bindings, 0).HasError());
        std::array<std::optional<Input::InputActionSourceToken>, Input::MaximumCollectedInputSources> retained;
        for (auto &slot : retained) {
            auto source = port.RegisterSource(std::span{&fixture.action, 1});
            REQUIRE(source.HasValue());
            slot.emplace(std::move(source).Value());
        }
    }
}  // namespace Horo::XR
