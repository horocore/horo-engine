#include "Horo/XR/XRInputProjection.h"
#include "XRSimulatorHostComposition.h"
#include "support/AllocationProbe.h"
#include "support/xr/XRSimulatorTestSupport.h"

#include <algorithm>
#include <catch2/generators/catch_generators.hpp>
#include <utility>

namespace {
    using namespace Horo;
    using namespace Horo::XR;
    using namespace Horo::XR::SimulatorFeatureTests;

    struct Neutralizer final : IXRBindingNeutralizer {
        void Neutralize(const XRSessionId &, std::uint64_t) noexcept override {}
    };

    struct BoundHost final : IXRSessionResources {
        Input::InputRouter router;
        Input::RawInputCollector collector;
        Input::ActionDescriptor action;
        Input::InputContextToken context;
        Neutralizer neutralizer;
        std::unique_ptr<XRActionBindingCoordinator> candidate;
        std::unique_ptr<XRActionBindingCoordinator> previous;
        std::unique_ptr<XRSimulatorRuntime> runtime;
        bool throwQuery{};
        bool shutdownOnQuery{};
        bool shutdownOnReplacement{};
        bool reenterOnQuery{};
        mutable bool reentryDenied{};
        XRSimulatorStep *editedOnQuery{};

        explicit BoundHost(std::string_view name = "gameplay.move", std::string_view scope = "editor.workspace")
            : action{Input::ActionId{std::string{name}}, Input::ActionValueType::Axis2D, Input::InputContextId{std::string{scope}}},
              context(router.PushContext(action.context, Input::InputContextKind::Gameplay)) {
            REQUIRE(router.SetActionMap({action}).HasValue());
            auto created = RuntimeInternal::XRSimulatorHostAccess::Create({*this, [this] {
                return Query();
            }});
            if (created.HasError())
                INFO(created.ErrorValue().message);
            REQUIRE(created.HasValue());
            runtime = std::move(created).Value();
        }

        const XRActionBindingCoordinator *Query() const {
            if (throwQuery)
                throw 1;
            if (editedOnQuery)
                editedOnQuery->actions[0].x = -1.0F;
            if (runtime && reenterOnQuery)
                reentryDenied = runtime->Reset().HasError();
            if (runtime && shutdownOnQuery)
                runtime->Shutdown();
            return candidate.get();
        }

        Result<void> Prepare(XRSessionPreparation stage, const XRSessionId &session, const XRFeaturePlan &) override {
            if (stage != XRSessionPreparation::InputAndUi)
                return Result<void>::Success();
            previous = std::move(candidate);
            candidate = std::make_unique<XRActionBindingCoordinator>(session, neutralizer);
            const std::array declarations{XRActionDeclaration{action.id,
                                                              action.context,
                                                              action.valueType,
                                                              {1},
                                                              XRTrackedDeviceRole::LeftController,
                                                              action.required}};
            const std::array suggestions{XRSuggestedActionBinding{action.id, {1}, {1}}};
            const std::array controls{XRProfileControl{{1}, {1}, XRTrackedDeviceRole::LeftController, action.valueType}};
            const std::array profiles{XRActiveInteractionProfile{XRTrackedDeviceRole::LeftController, {1}}};
            return candidate->Update(session, {1, declarations, suggestions, {}, {1}, router.Actions()}, controls, profiles);
        }

        void Release(XRSessionPreparation stage, const XRSessionId &session) noexcept override {
            if (stage != XRSessionPreparation::InputAndUi)
                return;
            if (candidate && candidate->Session() == session) {
                candidate.reset();
                candidate = std::move(previous);
            } else if (previous && previous->Session() == session) {
                previous.reset();
                if (shutdownOnReplacement)
                    runtime->Shutdown();
            }
        }

        XRSimulatorBindingFingerprint Fingerprint() const {
            auto value = RuntimeInternal::XRSimulatorHostAccess::BindingFingerprint(*candidate->Current());
            REQUIRE(value.HasValue());
            return value.Value();
        }

        XRSimulatorStep Controls() const {
            auto controls = runtime->Controls();
            controls.actionCount = 1;
            controls.actions[0] = {0, XRTrackedDeviceRole::LeftController, XRTrackedActionKind::Vector2, true, 0.5F, -0.25F};
            return controls;
        }

        XRSimulatorScenario Artifact() const {
            const std::array steps{Controls()};
            auto value = XRSimulatorScenario::Create({.steps = steps, .bindings = Fingerprint()});
            REQUIRE(value.HasValue());
            return std::move(value).Value();
        }
    };

    TEST_CASE("Simulator resolves actual semantic bindings and enters canonical Input commit", "[xr][simulator][bindings]") {
        BoundHost host;
        REQUIRE(host.candidate->Session() == host.runtime->Snapshot().session.session);
        REQUIRE(host.runtime->SetControls(host.Controls()).HasValue());
        REQUIRE(host.runtime->Step(Cutoff(1)).HasValue());
        const auto *snapshot = host.runtime->Tracking();
        REQUIRE(snapshot != nullptr);
        auto portResult = host.router.ActionCollection(host.context);
        REQUIRE(portResult.HasValue());
        auto port = std::move(portResult).Value();
        auto created = XRInputProjection::Create(port, host.candidate->Session(), *host.candidate->Current(), host.candidate->Revision());
        REQUIRE(created.HasValue());
        auto projection = std::move(created).Value();
        auto opened = port.Begin(host.collector.Commit());
        REQUIRE(opened.HasValue());
        auto frame = std::move(opened).Value();
        REQUIRE(projection
                    .Append(*snapshot, snapshot->Session(), snapshot->Revision(), snapshot->WorldOriginRevision(),
                            host.candidate->Revision(), frame)
                    .HasValue());
        REQUIRE(host.router.ReadAction(host.context, host.action.id).x == 0);
        REQUIRE(frame.Commit().HasValue());
        REQUIRE(host.router.ReadAction(host.context, host.action.id).x == 0.5F);
    }

    TEST_CASE("Fixed ticks receive only committed controller movement from a simulator replay",
              "[xr][simulator][bindings][gameplay]") {
        BoundHost host;
        enum class CutoffMode {
            Cancel,
            LoseFocus,
            RecoverInFrame,
            Commit
        };
        const auto interrupted = GENERATE(CutoffMode::Cancel, CutoffMode::LoseFocus, CutoffMode::RecoverInFrame);
        CAPTURE(interrupted);
        auto first = host.Controls();
        first.actions[0].x = -1.0F;
        const std::array steps{first, host.Controls()};
        const auto scenario = XRSimulatorScenario::Create({.steps = steps, .bindings = host.Fingerprint()});
        REQUIRE(scenario.HasValue());
        REQUIRE(host.runtime->LoadScenario(scenario.Value()).HasValue());
        REQUIRE(host.runtime->Replay().HasValue());

        constexpr Input::PlayerId player = 7;
        const auto port = host.router.ActionCollectionForPlayer(host.context, player);
        REQUIRE(port.HasValue());
        const auto session = host.candidate->Session();
        const auto revision = host.candidate->Revision();
        const auto projection = XRInputProjection::Create(port.Value(), session, *host.candidate->Current(), revision);
        REQUIRE(projection.HasValue());
        Input::GameplayInputFrameBuilder commands{host.action.id, {}, {}, {}};
        const auto collect = [&](const Input::FrameNumber serial, const CutoffMode mode) {
            const auto tick = host.runtime->Tick(Cutoff(serial));
            REQUIRE(tick.HasValue());
            REQUIRE(tick.Value().consumed);
            const auto *snapshot = host.runtime->Tracking();
            REQUIRE(snapshot);
            host.collector.BeginFrame(serial);
            if (mode == CutoffMode::LoseFocus || mode == CutoffMode::RecoverInFrame)
                host.collector.SetWindowState({.focused = false});
            if (mode == CutoffMode::RecoverInFrame || mode == CutoffMode::Commit)
                host.collector.SetWindowState({.focused = true});
            const auto &raw = host.collector.Commit();
            auto opened = port.Value().Begin(raw);
            REQUIRE(opened.HasValue());
            auto frame = std::move(opened).Value();
            REQUIRE(projection.Value()
                        .Append(*snapshot, session, snapshot->Revision(), snapshot->WorldOriginRevision(), revision, frame)
                        .HasValue());
            CHECK_FALSE(port.Value().ReadCollectedAxis(host.action.id).has_value());
            if (mode == CutoffMode::Cancel) {
                REQUIRE(frame.Cancel().HasValue());
                host.router.BeginFrame(raw);
            } else {
                REQUIRE(frame.Commit().HasValue());
                CHECK(port.Value().RoutingEligible() == (mode == CutoffMode::Commit));
                CHECK(port.Value().ReadCollectedAxis(host.action.id).has_value() == (mode == CutoffMode::Commit));
            }
            commands.Capture(host.router, host.context, player);
        };

        collect(1, interrupted);
        CHECK(commands.Consume(41) == Input::GameplayInputFrame{.tick = 41});
        collect(2, CutoffMode::Commit);
        // Exhaust the replay before the fixed update. Only the committed typed command may supply movement.
        const auto exhausted = host.runtime->Tick(Cutoff(3));
        REQUIRE(exhausted.HasValue());
        REQUIRE_FALSE(exhausted.Value().consumed);
        REQUIRE(host.runtime->Tracking() == nullptr);
        CHECK(commands.Consume(42) ==
              Input::GameplayInputFrame{.tick = 42, .moveX = 0.5F, .moveY = -0.25F, .moveDown = true, .movePressed = true});
        CHECK(commands.Consume(43) == Input::GameplayInputFrame{.tick = 43, .moveX = 0.5F, .moveY = -0.25F, .moveDown = true});

        host.collector.BeginFrame(3);
        host.router.BeginFrame(host.collector.Commit());
        commands.Capture(host.router, host.context, player);
        CHECK(commands.Consume(44) == Input::GameplayInputFrame{.tick = 44, .moveReleased = true});
        CHECK(commands.Consume(45) == Input::GameplayInputFrame{.tick = 45});
    }

    TEST_CASE("Simulator separates controller loss from projection loss in live and replayed Input", "[xr][simulator][bindings][loss]") {
        enum class Fault {
            Projection,
            Tracking,
            Disconnect
        };
        const auto fault = GENERATE(Fault::Projection, Fault::Tracking, Fault::Disconnect);
        BoundHost host;
        const auto tracked = host.Controls();
        auto lost = tracked;
        if (fault == Fault::Projection)
            lost.views[0].orientationValid = false;
        else {
            lost.sources[1].pose.positionValid = false;
            lost.sources[1].pose.orientationValid = false;
            lost.sources[1].state = fault == Fault::Disconnect ? XRTrackedDeviceState::Disconnected : XRTrackedDeviceState::TrackingLost;
        }
        if (fault == Fault::Disconnect)
            lost.actions[0] = {0, XRTrackedDeviceRole::LeftController, XRTrackedActionKind::Vector2, false, 0, 0};
        const std::array steps{tracked, lost, tracked};
        const auto replay = GENERATE(false, true);
        if (replay) {
            const auto scenario = XRSimulatorScenario::Create({.steps = steps, .bindings = host.Fingerprint()});
            REQUIRE(scenario.HasValue());
            const auto encoded = EncodeXRSimulatorScenario(scenario.Value());
            REQUIRE(encoded.HasValue());
            const auto imported = ParseXRSimulatorScenario(encoded.Value());
            REQUIRE(imported.HasValue());
            REQUIRE(host.runtime->LoadScenario(imported.Value()).HasValue());
            REQUIRE(host.runtime->Replay().HasValue());
        }
        REQUIRE(host.runtime->ArmCapture().HasValue());
        const auto port = host.router.ActionCollection(host.context);
        REQUIRE(port.HasValue());
        const auto session = host.candidate->Session();
        const auto revision = host.candidate->Revision();
        const auto projection = XRInputProjection::Create(port.Value(), session, *host.candidate->Current(), revision);
        REQUIRE(projection.HasValue());

        XRDeviceId controller;
        for (std::size_t index = 0; index < steps.size(); ++index) {
            CAPTURE(index);
            if (!replay)
                REQUIRE(host.runtime->SetControls(steps[index]).HasValue());
            const auto cutoff = Cutoff(index + 1);
            const auto advanced = replay ? host.runtime->Tick(cutoff) : host.runtime->Step(cutoff);
            REQUIRE(advanced.HasValue());
            REQUIRE(advanced.Value().consumed);
            const bool projectionLost = index == 1 && fault == Fault::Projection;
            const bool active = index != 1 || projectionLost;
            REQUIRE(advanced.Value().frame.actionCount == 1);
            CHECK(advanced.Value().frame.actions[0].active == active);
            CHECK(advanced.Value().frame.frame.acquiredImages == (projectionLost ? 0 : 1));
            const auto *snapshot = host.runtime->Tracking();
            REQUIRE(snapshot);
            REQUIRE(snapshot->Actions().size() == 1);
            if (index == 0)
                controller = snapshot->Actions()[0].device;
            const auto currentController = snapshot->Actions()[0].device;
            if (index == 2 && fault == Fault::Disconnect) {
                CHECK(currentController.slot.index == controller.slot.index);
                CHECK(currentController.slot.generation > controller.slot.generation);
                CHECK(QueryXRTrackedPose(*snapshot, controller, XRTrackedPoseKind::Grip, session, snapshot->Revision(),
                                         snapshot->WorldOriginRevision())
                          .HasError());
            } else
                CHECK(currentController == controller);
            CHECK(snapshot->Actions()[0].active == active);

            host.collector.BeginFrame(index + 1);
            auto opened = port.Value().Begin(host.collector.Commit());
            REQUIRE(opened.HasValue());
            auto frame = std::move(opened).Value();
            REQUIRE(projection.Value().Append(*snapshot, session, snapshot->Revision(), snapshot->WorldOriginRevision(), revision, frame)
                        .HasValue());
            REQUIRE(frame.Commit().HasValue());
            const auto &action = host.router.ReadAction(host.context, host.action.id);
            CHECK(action.x == (active ? 0.5F : 0.0F));
            CHECK(action.y == (active ? -0.25F : 0.0F));
        }
        REQUIRE(host.runtime->StopCapture().HasValue());
        const auto recorded = host.runtime->RecordedScenario();
        REQUIRE(recorded.HasValue());
        REQUIRE(recorded.Value().Steps().size() == steps.size());
        const auto &recordedLoss = recorded.Value().Steps()[1];
        CHECK(recordedLoss.views[0].orientationValid == lost.views[0].orientationValid);
        CHECK(recordedLoss.sources[1].state == lost.sources[1].state);
        CHECK(recordedLoss.actions[0].active == lost.actions[0].active);
        CHECK(recordedLoss.actions[0].x == lost.actions[0].x);
    }

    TEST_CASE("Simulator preserves controller disconnects while input is unfocused", "[xr][simulator][bindings][loss]") {
        BoundHost host;
        const bool replay = GENERATE(false, true);
        const bool disconnect = GENERATE(false, true);
        const auto tracked = host.Controls();
        auto unfocused = tracked;
        unfocused.event = XRSessionEvent::FocusLost;
        if (disconnect) {
            auto &left = unfocused.sources[1];
            left.state = XRTrackedDeviceState::Disconnected;
            left.pose.positionValid = false;
            left.pose.orientationValid = false;
            unfocused.actions[0] = {0, XRTrackedDeviceRole::LeftController, XRTrackedActionKind::Vector2, false, 0, 0};
        }
        auto resumed = tracked;
        resumed.event = XRSessionEvent::BecameFocused;
        const std::array steps{tracked, unfocused, resumed};
        if (replay) {
            const auto scenario = XRSimulatorScenario::Create({.steps = steps, .bindings = host.Fingerprint()});
            REQUIRE(scenario.HasValue());
            REQUIRE(host.runtime->LoadScenario(scenario.Value()).HasValue());
            REQUIRE(host.runtime->Replay().HasValue());
        }
        XRDeviceId original;
        for (std::size_t index = 0; index < steps.size(); ++index) {
            if (!replay)
                REQUIRE(host.runtime->SetControls(steps[index]).HasValue());
            const auto cutoff = Cutoff(index + 1);
            const auto advanced = replay ? host.runtime->Tick(cutoff) : host.runtime->Step(cutoff);
            REQUIRE(advanced.HasValue());
            REQUIRE(advanced.Value().frame.status == XRFrameStatus::Ok);
            REQUIRE(advanced.Value().frame.actionCount == 1);
            const auto *snapshot = host.runtime->Tracking();
            if (index == 1) {
                CHECK_FALSE(advanced.Value().frame.actions[0].active);
                CHECK(snapshot == nullptr);
                continue;
            }
            REQUIRE(snapshot);
            REQUIRE(snapshot->Actions().size() == 1);
            const auto &action = snapshot->Actions().front();
            CHECK(action.active);
            if (index == 0) {
                original = action.device;
                continue;
            }
            CHECK(action.device.slot.index == original.slot.index);
            CHECK(action.device.slot.generation == original.slot.generation + (disconnect ? 1U : 0U));
            const auto grip = QueryXRTrackedPose(*snapshot, original, XRTrackedPoseKind::Grip, snapshot->Session(), snapshot->Revision(),
                                                 snapshot->WorldOriginRevision());
            CHECK(grip.HasError() == disconnect);
        }
    }

    /** @brief Adds left aim between left grip and right grip in the default controller layout. */
    XRSimulatorStep WithLeftAim(XRSimulatorStep step) {
        step.sources[3] = step.sources[2];
        step.sources[2] = step.sources[1];
        step.sources[2].kind = XRTrackedPoseKind::Aim;
        ++step.sourceCount;
        return step;
    }

    TEST_CASE("Controller aim discovery replaces grip and action ownership once during capture and replay",
              "[xr][simulator][bindings][capabilities]") {
        BoundHost host;
        const auto grip = host.Controls();
        const auto both = WithLeftAim(grip);
        const std::array steps{grip, both, both};
        REQUIRE(host.runtime->ArmCapture().HasValue());
        for (const bool replay : {false, true}) {
            XRDeviceId original;
            XRDeviceId replacement;
            for (std::size_t index = 0; index < steps.size(); ++index) {
                CAPTURE(replay, index);
                if (!replay)
                    REQUIRE(host.runtime->SetControls(steps[index]).HasValue());
                const auto cutoff = Cutoff(index + 1);
                const auto advance = replay ? host.runtime->Tick(cutoff) : host.runtime->Step(cutoff);
                REQUIRE(advance.HasValue());
                REQUIRE(advance.Value().consumed);
                const auto *snapshot = host.runtime->Tracking();
                REQUIRE(snapshot);
                REQUIRE(snapshot->Actions().size() == 1);
                const auto &action = snapshot->Actions().front();
                REQUIRE(action.active);
                const auto devices = snapshot->Devices();
                const auto left = std::ranges::find(devices, XRTrackedDeviceRole::LeftController, &XRTrackedDeviceRecord::role);
                REQUIRE(left != devices.end());
                CHECK(action.device == left->id);
                CHECK(left->capabilities.Has(XRTrackedDeviceCapability::AimPose) == (index != 0));
                const auto pose = [&](const XRDeviceId &device, const XRTrackedPoseKind kind) {
                    return QueryXRTrackedPose(*snapshot, device, kind, snapshot->Session(), snapshot->Revision(),
                                              snapshot->WorldOriginRevision());
                };
                const auto currentGrip = pose(action.device, XRTrackedPoseKind::Grip);
                REQUIRE(currentGrip.HasValue());
                CHECK(currentGrip.Value().Source().id.slot.generation == action.device.slot.generation);
                if (index == 0) {
                    original = action.device;
                    continue;
                }
                if (index == 1)
                    replacement = action.device;
                CHECK(action.device == replacement);
                CHECK(action.device.slot.index == original.slot.index);
                CHECK(action.device.slot.generation > original.slot.generation);
                CHECK(pose(original, XRTrackedPoseKind::Grip).HasError());
                const auto aim = pose(action.device, XRTrackedPoseKind::Aim);
                REQUIRE(aim.HasValue());
                CHECK(aim.Value().Source().id.slot.generation == action.device.slot.generation);
            }
            if (!replay) {
                REQUIRE(host.runtime->StopCapture().HasValue());
                const auto recording = host.runtime->RecordedScenario();
                REQUIRE(recording.HasValue());
                REQUIRE(host.runtime->LoadScenario(recording.Value()).HasValue());
                REQUIRE(host.runtime->Replay().HasValue());
            }
        }
    }

    TEST_CASE("Simulator replay preserves independent grip and aim loss on the same controller", "[xr][simulator][bindings][loss]") {
        BoundHost host;
        const auto tracked = WithLeftAim(host.Controls());
        auto partial = tracked;
        const auto lost = GENERATE(XRTrackedPoseKind::Grip, XRTrackedPoseKind::Aim);
        auto &lostSource = partial.sources[lost == XRTrackedPoseKind::Grip ? 1 : 2];
        lostSource.state = XRTrackedDeviceState::TrackingLost;
        lostSource.pose.positionValid = false;
        lostSource.pose.orientationValid = false;
        auto contradictory = partial;
        contradictory.sources[lost == XRTrackedPoseKind::Grip ? 1 : 2].state = XRTrackedDeviceState::Disconnected;
        const std::array invalidSteps{contradictory};
        REQUIRE(XRSimulatorScenario::Create({.steps = invalidSteps, .bindings = host.Fingerprint()}).HasError());
        const std::array steps{tracked, partial, tracked};
        const auto scenario = XRSimulatorScenario::Create({.steps = steps, .bindings = host.Fingerprint()});
        REQUIRE(scenario.HasValue());
        const auto encoded = EncodeXRSimulatorScenario(scenario.Value());
        REQUIRE(encoded.HasValue());
        const auto imported = ParseXRSimulatorScenario(encoded.Value());
        REQUIRE(imported.HasValue());
        REQUIRE(host.runtime->LoadScenario(imported.Value()).HasValue());
        REQUIRE(host.runtime->Replay().HasValue());

        XRDeviceId controller;
        for (std::size_t index = 0; index < steps.size(); ++index) {
            CAPTURE(index);
            const auto advanced = host.runtime->Tick(Cutoff(index + 1));
            REQUIRE(advanced.HasValue());
            REQUIRE(advanced.Value().consumed);
            const auto *snapshot = host.runtime->Tracking();
            REQUIRE(snapshot);
            REQUIRE(snapshot->Actions().size() == 1);
            const auto &action = snapshot->Actions().front();
            CHECK(action.active);
            CHECK(action.x == 0.5F);
            if (index == 0)
                controller = action.device;
            CHECK(action.device == controller);
            for (const auto kind : {XRTrackedPoseKind::Grip, XRTrackedPoseKind::Aim}) {
                const auto pose = QueryXRTrackedPose(*snapshot, controller, kind, snapshot->Session(), snapshot->Revision(),
                                                      snapshot->WorldOriginRevision());
                CHECK(pose.HasValue() == (index != 1 || kind != lost));
            }
        }
    }

    TEST_CASE("Simulator persisted binding ordinals reject changed semantic schema and accept fresh genuine sessions",
              "[xr][simulator][bindings]") {
        BoundHost first;
        const auto artifact = first.Artifact();
        const auto fingerprint = first.Fingerprint();
        BoundHost same;
        REQUIRE(same.Fingerprint() == fingerprint);
        REQUIRE(same.runtime->LoadScenario(artifact).HasValue());
        REQUIRE(same.runtime->Replay().HasValue());
        REQUIRE(same.runtime->Tick(Cutoff(1)).Value().consumed);
        SECTION("action changed") {
            BoundHost other{"gameplay.look"};
            const auto prior = other.runtime->Snapshot().session.session;
            REQUIRE(other.Fingerprint() != fingerprint);
            REQUIRE(other.runtime->LoadScenario(artifact).HasError());
            REQUIRE(other.runtime->Snapshot().session.session == prior);
            REQUIRE(other.runtime->SetControls(other.Controls()).HasValue());
            REQUIRE(other.runtime->Step(Cutoff(1)).HasValue());
        }
        SECTION("context changed") {
            BoundHost other{"gameplay.move", "other.context"};
            REQUIRE(other.Fingerprint() != fingerprint);
            REQUIRE(other.runtime->LoadScenario(artifact).HasError());
        }
    }

    TEST_CASE("Simulator scenario replacement retires held interactive actions before explicit replay",
              "[xr][simulator][bindings][lifecycle]") {
        BoundHost host;
        const auto artifact = host.Artifact();
        REQUIRE(host.runtime->SetControls(host.Controls()).HasValue());
        REQUIRE(host.runtime->Step(Cutoff(1)).Value().consumed);
        REQUIRE(host.runtime->Tracking());
        REQUIRE(host.runtime->Tracking()->Actions().size() == 1);
        REQUIRE(host.runtime->Tracking()->Actions().front().active);
        const auto previous = host.runtime->Snapshot().session.session;

        REQUIRE(host.runtime->LoadScenario(artifact).HasValue());
        REQUIRE(host.runtime->Snapshot().session.session != previous);
        REQUIRE(host.runtime->Tracking() == nullptr);
        REQUIRE(host.runtime->Step(Cutoff(1)).Value().consumed);
        REQUIRE(host.runtime->Tracking());
        CHECK(host.runtime->Tracking()->Actions().empty());

        REQUIRE(host.runtime->Replay().HasValue());
        REQUIRE(host.runtime->Tick(Cutoff(1)).Value().consumed);
        REQUIRE(host.runtime->Tracking());
        REQUIRE(host.runtime->Tracking()->Actions().size() == 1);
        CHECK(host.runtime->Tracking()->Actions().front().active);
        CHECK(host.runtime->Tracking()->Actions().front().x == 0.5F);
    }

    TEST_CASE("Simulator resets interactive controls independently of stale replay bindings", "[xr][simulator][bindings][lifecycle]") {
        BoundHost host;
        constexpr std::array startup{XRSessionEvent::Started, XRSessionEvent::BecameVisible, XRSessionEvent::BecameFocused};
        const std::array steps{Event(startup[0]), Event(startup[1]), Event(startup[2]), host.Controls()};
        const auto artifact =
            XRSimulatorScenario::Create({.initialState = XRSimulatorInitialState::Ready, .steps = steps, .bindings = host.Fingerprint()});
        REQUIRE(artifact.HasValue());
        REQUIRE(host.runtime->LoadScenario(artifact.Value()).HasValue());
        REQUIRE(host.runtime->SetControls(host.Controls()).HasValue());
        const auto previous = host.runtime->Snapshot().session.session;
        host.action.id = Input::ActionId{"gameplay.look"};
        REQUIRE(host.router.SetActionMap({host.action}).HasValue());

        const auto reset = host.runtime->Reset();
        REQUIRE(reset.HasValue());
        const auto replacement = host.runtime->Snapshot();
        CHECK(replacement.session.session != previous);
        CHECK(replacement.session.state == XRSessionState::Ready);
        CHECK(replacement.playback == XRSimulatorPlayback::Paused);
        CHECK(host.Fingerprint() != artifact.Value().BindingFingerprint());
        CHECK(host.runtime->Controls().actionCount == 0);
        CHECK(host.runtime->Tracking() == nullptr);

        std::uint64_t serial = 1;
        for (const auto event : startup) {
            REQUIRE(host.runtime->SetControls(Event(event)).HasValue());
            REQUIRE(host.runtime->Step(Cutoff(serial++)).Value().consumed);
        }
        REQUIRE(host.runtime->Step(Cutoff(serial++)).Value().consumed);
        REQUIRE(host.runtime->Tracking());
        CHECK(host.runtime->Tracking()->Actions().empty());
        REQUIRE(host.runtime->SetControls(host.Controls()).HasValue());
        REQUIRE(host.runtime->Step(Cutoff(serial)).Value().consumed);
        const auto *interactive = host.runtime->Tracking();
        REQUIRE(interactive);
        REQUIRE(interactive->Actions().size() == 1);
        CHECK(interactive->Actions().front().active);

        const auto replay = host.runtime->Replay();
        REQUIRE(replay.HasError());
        CHECK(ErrorChainContains(replay.ErrorValue(), XRErrors::OperationIncompatible.domain, XRErrors::OperationIncompatible.code));
        CHECK(host.runtime->Snapshot().session.session == replacement.session.session);
        CHECK(host.runtime->Tracking() == interactive);
    }

    TEST_CASE("An emptied replay artifact cannot replace a live controller session", "[xr][simulator][bindings][lifecycle]") {
        BoundHost host;
        auto source = host.Artifact();
        const auto transferred = std::move(source);
        REQUIRE(source.Steps().empty());
        REQUIRE(host.runtime->SetControls(host.Controls()).HasValue());
        REQUIRE(host.runtime->ArmCapture().HasValue());
        REQUIRE(host.runtime->Step(Cutoff(1)).Value().consumed);
        const auto before = host.runtime->Snapshot();
        const auto *tracking = host.runtime->Tracking();
        REQUIRE(tracking);
        REQUIRE(tracking->Actions().size() == 1);

        const auto rejected = host.runtime->LoadScenario(source);
        REQUIRE(rejected.HasError());
        CHECK(ErrorChainContains(rejected.ErrorValue(), XRSimulatorErrors::Invalid.domain, XRSimulatorErrors::Invalid.code));
        CHECK(host.runtime->Snapshot().session.session == before.session.session);
        CHECK(host.runtime->Tracking() == tracking);
        CHECK(host.runtime->Snapshot().capture.state == XRSimulatorCaptureState::Capturing);
        REQUIRE(host.runtime->Step(Cutoff(2)).Value().consumed);
        CHECK(host.runtime->Snapshot().capture.steps == 2);

        REQUIRE(host.runtime->LoadScenario(transferred).HasValue());
        REQUIRE(host.runtime->Replay().HasValue());
        REQUIRE(host.runtime->Tick(Cutoff(1)).Value().consumed);
        REQUIRE(host.runtime->Tracking());
        REQUIRE(host.runtime->Tracking()->Actions().size() == 1);
        CHECK(host.runtime->Tracking()->Actions().front().active);
    }

    TEST_CASE("Simulator rejects forged binding ordinals before replacing a published session", "[xr][simulator][bindings]") {
        BoundHost host;
        REQUIRE(host.runtime->SetControls(host.Controls()).HasValue());
        REQUIRE(host.runtime->Step(Cutoff(1)).HasValue());
        const auto before = host.runtime->Snapshot();
        const auto *tracking = host.runtime->Tracking();
        REQUIRE(tracking);
        REQUIRE(host.runtime->ArmCapture().HasValue());
        const auto bindingError = GENERATE(false, true);
        auto invalid = host.Controls();
        if (bindingError) {
            invalid.actions[0].kind = XRTrackedActionKind::Scalar;
            invalid.actions[0].y = 0;
        } else
            invalid.actions[0].bindingIndex = 1;
        const std::array steps{host.Controls(), invalid};
        const auto scenario = XRSimulatorScenario::Create({.steps = steps, .bindings = host.Fingerprint()});
        REQUIRE(scenario.HasValue());
        const auto rejected = host.runtime->LoadScenario(scenario.Value());
        REQUIRE(rejected.HasError());
        const auto &expected = bindingError ? XRErrors::OperationIncompatible : XRErrors::OperationUnsupported;
        CHECK(ErrorChainContains(rejected.ErrorValue(), expected.domain, expected.code));
        CHECK(host.runtime->Snapshot().session.session == before.session.session);
        CHECK(host.runtime->Snapshot().cursor == before.cursor);
        CHECK(host.runtime->Tracking() == tracking);
        CHECK(host.runtime->Snapshot().capture.state == XRSimulatorCaptureState::Armed);
        REQUIRE(host.runtime->Step(Cutoff(2)).Value().consumed);
    }

    TEST_CASE("Simulator changed binding revision and throwing authority revoke stale tracking", "[xr][simulator][bindings]") {
        BoundHost host;
        REQUIRE(host.runtime->SetControls(host.Controls()).HasValue());
        REQUIRE(host.runtime->Step(Cutoff(1)).HasValue());
        REQUIRE(host.runtime->Tracking() != nullptr);
        SECTION("shutdown coordinator") {
            host.candidate->Shutdown();
        }
        SECTION("throwing query") {
            host.throwQuery = true;
        }
        REQUIRE(host.runtime->Step(Cutoff(2)).HasError());
        REQUIRE(host.runtime->Tracking() == nullptr);
        REQUIRE(host.runtime->Snapshot().cursor == 1);
    }

    TEST_CASE("Simulator control admission withdraws retired bindings before staging new input",
              "[xr][simulator][bindings][lifecycle]") {
        BoundHost host;
        REQUIRE(host.runtime->SetControls(host.Controls()).HasValue());
        REQUIRE(host.runtime->ArmCapture().HasValue());
        REQUIRE(host.runtime->Step(Cutoff(1)).Value().consumed);
        REQUIRE(host.runtime->Tracking());
        auto next = host.Controls();
        next.actions[0].x = 0.75F;
        const auto *expected = &XRErrors::CapabilityStale;
        SECTION("the binding coordinator shuts down") {
            host.candidate->Shutdown();
        }
        SECTION("the binding query fails") {
            host.throwQuery = true;
            expected = &XRErrors::OperationUnavailable;
        }
        const auto rejected = host.runtime->SetControls(next);
        REQUIRE(rejected.HasError());
        CHECK(ErrorChainContains(rejected.ErrorValue(), expected->domain, expected->code));
        CHECK(host.runtime->Controls().actions[0].x == 0.5F);
        CHECK(host.runtime->Tracking() == nullptr);
        const auto snapshot = host.runtime->Snapshot();
        CHECK(snapshot.playback == XRSimulatorPlayback::Failed);
        CHECK(snapshot.cursor == 1);
        CHECK(snapshot.capture.state == XRSimulatorCaptureState::Partial);
        CHECK(snapshot.capture.steps == 1);
        host.throwQuery = false;
        REQUIRE(host.runtime->Reset().HasValue());
        REQUIRE(host.runtime->SetControls(next).HasValue());
        REQUIRE(host.runtime->Step(Cutoff(1)).Value().consumed);
        REQUIRE(host.runtime->Tracking());
        REQUIRE(host.runtime->Tracking()->Actions().size() == 1);
        CHECK(host.runtime->Tracking()->Actions().front().x == 0.75F);
    }

    TEST_CASE("Simulator control admission snapshots the input before querying its binding owner",
              "[xr][simulator][bindings][lifecycle]") {
        BoundHost host;
        auto controls = host.Controls();
        host.editedOnQuery = &controls;
        host.reenterOnQuery = true;
        REQUIRE(host.runtime->SetControls(controls).HasValue());
        CHECK(host.reentryDenied);
        CHECK(controls.actions[0].x == -1.0F);
        CHECK(host.runtime->Controls().actions[0].x == 0.5F);
    }

    TEST_CASE("Simulator capture admission withdraws stale action evidence before another input cutoff",
              "[xr][simulator][bindings][lifecycle]") {
        BoundHost host;
        REQUIRE(host.runtime->SetControls(host.Controls()).HasValue());
        REQUIRE(host.runtime->ArmCapture().HasValue());
        REQUIRE(host.runtime->Step(Cutoff(1)).Value().consumed);
        REQUIRE(host.runtime->StopCapture().HasValue());
        const auto *held = host.runtime->Tracking();
        REQUIRE(held);
        REQUIRE(held->Actions().size() == 1);
        REQUIRE(held->Actions().front().active);
        const auto session = held->Session();

        const auto *expected = &XRErrors::CapabilityStale;
        SECTION("the input binding owner shuts down") {
            host.candidate->Shutdown();
        }
        SECTION("the host cannot verify the current binding owner") {
            host.throwQuery = true;
            expected = &XRErrors::OperationUnavailable;
        }
        const auto refused = host.runtime->ArmCapture();
        REQUIRE(refused.HasError());
        CHECK(ErrorChainContains(refused.ErrorValue(), expected->domain, expected->code));
        CHECK(host.runtime->Tracking() == nullptr);
        const auto snapshot = host.runtime->Snapshot();
        CHECK(snapshot.playback == XRSimulatorPlayback::Failed);
        CHECK(snapshot.cursor == 1);
        CHECK(snapshot.capture.state == XRSimulatorCaptureState::Complete);
        REQUIRE(host.runtime->RecordedScenario().HasValue());

        host.throwQuery = false;
        REQUIRE(host.runtime->Reset().HasValue());
        CHECK(host.runtime->Snapshot().session.session != session);
        REQUIRE(host.runtime->ArmCapture().HasValue());
        REQUIRE(host.runtime->Step(Cutoff(1)).Value().consumed);
        REQUIRE(host.runtime->Tracking());
        CHECK(host.runtime->Tracking()->Actions().empty());
        REQUIRE(host.runtime->SetControls(host.Controls()).HasValue());
        REQUIRE(host.runtime->Step(Cutoff(2)).Value().consumed);
        REQUIRE(host.runtime->Tracking());
        REQUIRE(host.runtime->Tracking()->Actions().size() == 1);
        CHECK(host.runtime->Tracking()->Actions().front().active);
    }

    TEST_CASE("Simulator compatibility encoding separates semantic field boundaries", "[xr][simulator][bindings]") {
        BoundHost first{"ab", "c"};
        BoundHost second{"a", "bc"};
        const XRSimulatorBindingFingerprint golden{std::byte{0xca}, std::byte{0x17}, std::byte{0x8e}, std::byte{0x1c}, std::byte{0x67},
                                                   std::byte{0x66}, std::byte{0xb3}, std::byte{0x8c}, std::byte{0x0a}, std::byte{0xc6},
                                                   std::byte{0x42}, std::byte{0xe3}, std::byte{0x8e}, std::byte{0xb1}, std::byte{0x4a},
                                                   std::byte{0xf5}, std::byte{0xd0}, std::byte{0x39}, std::byte{0x24}, std::byte{0xb2},
                                                   std::byte{0xdc}, std::byte{0x15}, std::byte{0x0d}, std::byte{0xf9}, std::byte{0x5c},
                                                   std::byte{0xac}, std::byte{0x0c}, std::byte{0x7f}, std::byte{0xfb}, std::byte{0x35},
                                                   std::byte{0x01}, std::byte{0x0f}};
        REQUIRE(first.Fingerprint() == golden);
        REQUIRE(first.Fingerprint() != second.Fingerprint());
    }

    TEST_CASE("Simulator retained old-owner Input evidence cannot issue new-owner commands", "[xr][simulator][bindings][identity]") {
        BoundHost host;
        REQUIRE(host.runtime->SetControls(host.Controls()).HasValue());
        REQUIRE(host.runtime->Step(Cutoff(1)).HasValue());
        const auto retained = *host.runtime->Tracking();
        REQUIRE(host.runtime->Reset().HasValue());
        auto portResult = host.router.ActionCollection(host.context);
        REQUIRE(portResult.HasValue());
        auto port = std::move(portResult).Value();
        const auto session = host.runtime->Snapshot().session.session;
        auto created = XRInputProjection::Create(port, session, *host.candidate->Current(), host.candidate->Revision());
        REQUIRE(created.HasValue());
        auto projection = std::move(created).Value();
        auto opened = port.Begin(host.collector.Commit());
        REQUIRE(opened.HasValue());
        auto frame = std::move(opened).Value();
        REQUIRE(projection.Append(retained, session, retained.Revision(), retained.WorldOriginRevision(), host.candidate->Revision(), frame)
                    .HasError());
        REQUIRE(frame.Commit().HasValue());
        REQUIRE(host.router.ReadAction(host.context, host.action.id).x == 0);
    }

    TEST_CASE("Simulator prepared genuine binding sampling and recording allocate no C++ storage",
              "[xr][simulator][bindings][allocation]") {
        BoundHost host;
        REQUIRE(host.runtime->SetControls(host.Controls()).HasValue());
        REQUIRE(host.runtime->ArmCapture({.maximumSteps = 1}).HasValue());
        const auto cutoff = Cutoff(1);
        const auto before = Tests::AllocationProbe::Count();
        const auto advanced = host.runtime->Step(cutoff);
        const auto after = Tests::AllocationProbe::Count();
        REQUIRE(advanced.HasValue());
        REQUIRE(advanced.Value().consumed);
        REQUIRE(after == before);
        REQUIRE(host.runtime->Tracking()->Actions().size() == 1);
    }

    TEST_CASE("Simulator replacement cannot report success after outgoing input requests shutdown",
              "[xr][simulator][bindings][lifecycle]") {
        BoundHost host;
        const auto artifact = host.Artifact();
        REQUIRE(host.runtime->LoadScenario(artifact).HasValue());
        REQUIRE(host.runtime->SetControls(host.Controls()).HasValue());
        REQUIRE(host.runtime->ArmCapture().HasValue());
        REQUIRE(host.runtime->Step(Cutoff(1)).Value().consumed);
        REQUIRE(host.runtime->Tracking());
        REQUIRE(host.runtime->Tracking()->Actions().size() == 1);
        REQUIRE(host.runtime->Tracking()->Actions().front().active);

        host.shutdownOnReplacement = true;
        const auto rejected = [](const Result<void> &result) {
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == XRErrors::OperationUnavailable.code.Value());
        };
        SECTION("reset") {
            rejected(host.runtime->Reset());
        }
        SECTION("load") {
            rejected(host.runtime->LoadScenario(artifact));
        }
        SECTION("replay") {
            rejected(host.runtime->Replay());
        }
        CHECK_FALSE(host.previous);
        CHECK_FALSE(host.candidate);
        CHECK(host.runtime->Tracking() == nullptr);
        CHECK(host.runtime->Snapshot().playback == XRSimulatorPlayback::Stopped);
        CHECK(host.runtime->Snapshot().capture.state == XRSimulatorCaptureState::Partial);
        CHECK(host.runtime->Run().HasError());
    }

    TEST_CASE("Simulator trusted query contains reentry and deferred shutdown", "[xr][simulator][bindings][lifecycle]") {
        BoundHost host;
        host.reenterOnQuery = true;
        REQUIRE(host.runtime->Step(Cutoff(1)).HasValue());
        REQUIRE(host.reentryDenied);
        host.reenterOnQuery = false;
        host.shutdownOnQuery = true;
        SECTION("while consuming input") {
            REQUIRE(host.runtime->Step(Cutoff(2)).HasError());
        }
        SECTION("while staging input") {
            REQUIRE(host.runtime->SetControls(host.Controls()).HasError());
            CHECK(host.runtime->Controls().actionCount == 0);
        }
        REQUIRE(host.runtime->Tracking() == nullptr);
        REQUIRE(host.runtime->Snapshot().playback == XRSimulatorPlayback::Stopped);
    }
}  // namespace
