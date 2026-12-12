#include "support/AllocationProbe.h"
#include "support/xr/XRSimulatorTestSupport.h"

#include <algorithm>
#include <catch2/generators/catch_generators.hpp>
#include <thread>
#include <utility>

namespace {
    using namespace Horo::XR;
    using namespace Horo::XR::SimulatorFeatureTests;

    TEST_CASE("Simulator run pause step reset and replay share genuine canonical sessions", "[xr][simulator][runtime]") {
        auto runtime = Runtime();
        const auto initial = runtime->Snapshot().session.session;
        REQUIRE(runtime->Snapshot().session.state == XRSessionState::Focused);
        REQUIRE_FALSE(runtime->Tick(Cutoff(1)).Value().consumed);
        REQUIRE(runtime->Run().HasValue());
        REQUIRE(runtime->Tick(Cutoff(1)).Value().consumed);
        REQUIRE(runtime->Tracking() != nullptr);
        REQUIRE(runtime->Pause().HasValue());
        REQUIRE_FALSE(runtime->Tick(Cutoff(2)).Value().consumed);
        REQUIRE(runtime->Step(Cutoff(2)).Value().consumed);
        REQUIRE(runtime->Step(Cutoff(2)).HasError());
        REQUIRE(runtime->Reset().HasValue());
        REQUIRE(runtime->Snapshot().session.session != initial);
        REQUIRE(runtime->Tracking() == nullptr);
        const std::array steps{runtime->Controls(), runtime->Controls()};
        REQUIRE(runtime->LoadScenario(Scenario(steps)).HasValue());
        const auto loaded = runtime->Snapshot().session.session;
        REQUIRE(runtime->Replay().HasValue());
        REQUIRE(runtime->Snapshot().session.session != loaded);
        REQUIRE(runtime->Tick(Cutoff(1)).Value().consumed);
        REQUIRE(runtime->Tick(Cutoff(2)).Value().consumed);
        REQUIRE_FALSE(runtime->Tick(Cutoff(3)).Value().consumed);
        REQUIRE(runtime->Snapshot().playback == XRSimulatorPlayback::Paused);
        CHECK(runtime->Tracking() == nullptr);
        const auto exhausted = runtime->Snapshot();
        const auto resumed = runtime->Run();
        REQUIRE(resumed.HasError());
        CHECK(resumed.ErrorValue().code.Value() == XRErrors::OperationUnavailable.code.Value());
        CHECK(runtime->Snapshot().playback == XRSimulatorPlayback::Paused);
        CHECK(runtime->Snapshot().cursor == exhausted.cursor);
        CHECK(runtime->Snapshot().session.session == exhausted.session.session);
        REQUIRE(runtime->Replay().HasValue());
        CHECK(runtime->Snapshot().session.session != exhausted.session.session);
        CHECK(runtime->Tick(Cutoff(1)).Value().consumed);
    }

    TEST_CASE("Simulator consumes ordered host simulation cutoffs without recording a rejected frame", "[xr][simulator][runtime]") {
        auto runtime = Runtime();
        REQUIRE(runtime->ArmCapture().HasValue());
        const auto first = Cutoff(1);
        REQUIRE(runtime->Step(first).Value().consumed);
        REQUIRE(runtime->Tracking());
        const auto revision = runtime->Tracking()->Revision();

        auto stale = Cutoff(2);
        stale.simulation = Value<XRSimulationTime>(0);
        const auto rejected = runtime->Step(stale);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == XRErrors::TimeDomainIncompatible.code.Value());
        CHECK(runtime->Snapshot().cursor == 1);
        CHECK(runtime->Snapshot().capture.steps == 1);
        REQUIRE(runtime->Tracking());
        CHECK(runtime->Tracking()->Revision() == revision);

        // A second input frame at the same fixed tick is still a fresh opportunity.
        auto paused = stale;
        paused.simulation = first.simulation;
        REQUIRE(runtime->Step(paused).Value().consumed);
        REQUIRE(runtime->StopCapture().HasValue());
        const auto captured = runtime->RecordedScenario();
        REQUIRE(captured.HasValue());
        CHECK(captured.Value().Steps().size() == 2);

        REQUIRE(runtime->Reset().HasValue());
        const XRSimulatorCutoff fresh{1, Value<XRSimulationTime>(0)};
        REQUIRE(runtime->Step(fresh).Value().consumed);
    }

    TEST_CASE("Simulator stops a prepared Ready session and records the canonical transition once", "[xr][simulator][lifecycle]") {
        auto runtime = Runtime();
        const std::array steps{Event(XRSessionEvent::Started)};
        const auto scenario = XRSimulatorScenario::Create({.initialState = XRSimulatorInitialState::Ready, .steps = steps});
        REQUIRE(scenario.HasValue());
        REQUIRE(runtime->LoadScenario(scenario.Value()).HasValue());
        const auto prepared = runtime->Snapshot().session;
        REQUIRE(prepared.state == XRSessionState::Ready);
        REQUIRE(prepared.session.IsValid());
        REQUIRE_FALSE(prepared.admitsFrames);
        REQUIRE(runtime->ArmCapture().HasValue());

        REQUIRE(runtime->Stop().HasValue());
        const auto stopped = runtime->Snapshot();
        CHECK(stopped.playback == XRSimulatorPlayback::Stopped);
        CHECK(stopped.session.state == XRSessionState::Stopping);
        CHECK(stopped.session.session == prepared.session);
        CHECK(stopped.capture.state == XRSimulatorCaptureState::Partial);
        CHECK(runtime->Tracking() == nullptr);
        REQUIRE(runtime->Stop().HasValue());
        CHECK(runtime->Snapshot().capture.steps == 1);

        const auto recorded = runtime->RecordedScenario();
        CHECK(recorded.HasValue());
        if (recorded.HasValue()) {
            CHECK(recorded.Value().InitialState() == XRSimulatorInitialState::Ready);
            CHECK_FALSE(recorded.Value().Complete());
            REQUIRE(recorded.Value().Steps().size() == 1);
            CHECK(recorded.Value().Steps().front().event == XRSessionEvent::Stopping);
            CHECK_FALSE(recorded.Value().Steps().front().executeFrame);
            auto replay = Runtime();
            REQUIRE(replay->LoadScenario(recorded.Value()).HasValue());
            REQUIRE(replay->Replay().HasValue());
            const auto outcome = replay->Tick(Cutoff(1));
            REQUIRE(outcome.HasValue());
            CHECK(outcome.Value().consumed);
            CHECK(outcome.Value().frame.session.state == XRSessionState::Stopping);
        }

        REQUIRE(runtime->Reset().HasValue());
        CHECK(runtime->Snapshot().session.state == XRSessionState::Ready);
        CHECK(runtime->Snapshot().session.session != prepared.session);
    }

    TEST_CASE("Simulator focus tracking loss and terminal events revoke prior publication", "[xr][simulator][runtime]") {
        auto runtime = Runtime();
        REQUIRE(runtime->Step(Cutoff(1)).HasValue());
        REQUIRE(runtime->Tracking() != nullptr);
        REQUIRE(runtime->SetControls(Event(XRSessionEvent::FocusLost)).HasValue());
        REQUIRE(runtime->Step(Cutoff(2)).HasValue());
        REQUIRE(runtime->Tracking() == nullptr);
        REQUIRE(runtime->Snapshot().session.state == XRSessionState::Visible);
        REQUIRE(runtime->SetControls(Event(XRSessionEvent::BecameFocused)).HasValue());
        REQUIRE(runtime->Step(Cutoff(3)).HasValue());
        REQUIRE(runtime->Step(Cutoff(4)).HasValue());
        REQUIRE(runtime->Tracking() != nullptr);
        REQUIRE(runtime->SetControls(Event(XRSessionEvent::SessionLost)).HasValue());
        REQUIRE(runtime->Step(Cutoff(5)).HasValue());
        REQUIRE(runtime->Tracking() == nullptr);
        REQUIRE(runtime->Snapshot().playback == XRSimulatorPlayback::Failed);
        REQUIRE(runtime->Run().HasError());
        REQUIRE(runtime->Reset().HasValue());
    }

    TEST_CASE("Terminal simulator owners cannot admit new controls or events", "[xr][simulator][runtime]") {
        const bool loss = GENERATE(false, true);
        auto runtime = Runtime();
        if (loss) {
            REQUIRE(runtime->SetControls(Event(XRSessionEvent::SessionLost)).HasValue());
            REQUIRE(runtime->Step(Cutoff(1)).Value().consumed);
        } else {
            REQUIRE(runtime->Stop().HasValue());
        }
        const auto terminal = runtime->Snapshot();
        const auto position = runtime->Controls().sources.front().pose.position;
        auto controls = runtime->Controls();
        controls.sources.front().pose.position.x += 1.0F;
        const auto edited = runtime->SetControls(controls);
        CHECK(edited.HasError());
        if (edited.HasError())
            CHECK(edited.ErrorValue().code.Value() == XRErrors::OperationUnavailable.code.Value());
        const auto queued = runtime->SetControls(Event(XRSessionEvent::BecameFocused));
        CHECK(queued.HasError());
        if (queued.HasError())
            CHECK(queued.ErrorValue().code.Value() == XRErrors::OperationUnavailable.code.Value());
        CHECK(runtime->Snapshot().playback == terminal.playback);
        CHECK(runtime->Snapshot().cursor == terminal.cursor);
        CHECK(runtime->Controls().sources.front().pose.position == position);
    }

    TEST_CASE("Simulator rejects unsupported view count without partially acquiring images", "[xr][simulator][runtime]") {
        auto runtime = Runtime();
        auto controls = runtime->Controls();
        controls.viewCount = 3;
        REQUIRE(runtime->SetControls(controls).HasValue());
        const auto outcome = runtime->Step(Cutoff(1));
        REQUIRE(outcome.HasValue());
        REQUIRE(outcome.Value().frame.status == XRFrameStatus::CapacityExceeded);
        REQUIRE(outcome.Value().frame.frame.acquiredImages == 0);
        REQUIRE(runtime->Tracking() == nullptr);
    }

    TEST_CASE("Simulator owner incarnations and canonical replacement fence retained snapshots", "[xr][simulator][identity]") {
        auto first = Runtime();
        auto second = Runtime();
        REQUIRE(first->Step(Cutoff(1)).HasValue());
        const auto retained = *first->Tracking();
        const auto original = first->Snapshot().session.session;
        const auto other = second->Snapshot().session.session;
        REQUIRE(original.system.runtime != other.system.runtime);
        REQUIRE(original.system.runtime.Value() >= (std::uint64_t{1} << 32));
        REQUIRE(ValidateXRTrackingSnapshot(retained, other, retained.Revision(), retained.WorldOriginRevision()).HasError());
        REQUIRE(first->Reset().HasValue());
        const auto replacement = first->Snapshot().session.session;
        REQUIRE(replacement.system.runtime == original.system.runtime);
        REQUIRE(replacement != original);
        REQUIRE(ValidateXRTrackingSnapshot(retained, replacement, retained.Revision(), retained.WorldOriginRevision()).HasError());
        first.reset();
        auto recreated = Runtime();
        REQUIRE(recreated->Snapshot().session.session.system.runtime != original.system.runtime);
        REQUIRE(
            ValidateXRTrackingSnapshot(retained, recreated->Snapshot().session.session, retained.Revision(), retained.WorldOriginRevision())
                .HasError());
    }

    TEST_CASE("Simulator does not expose live controls to a foreign lane", "[xr][simulator][lifecycle]") {
        auto runtime = Runtime();
        REQUIRE(runtime->Controls().sourceCount > 0);
        REQUIRE(runtime->Step(Cutoff(1)).Value().consumed);
        REQUIRE(runtime->Tracking());

        bool foreignSession{};
        bool foreignTracking{};
        bool foreignControls{};
        {
            const std::jthread reader{[&] {
                foreignSession = runtime->Snapshot().session.session.IsValid();
                foreignTracking = runtime->Tracking() != nullptr;
                const auto &controls = runtime->Controls();
                foreignControls = controls.executeFrame || controls.shouldRender || controls.sourceCount != 0;
            }};
        }
        CHECK_FALSE(foreignSession);
        CHECK_FALSE(foreignTracking);
        CHECK_FALSE(foreignControls);
        CHECK(runtime->Controls().sourceCount > 0);
    }

    TEST_CASE("Simulator queued old-session events never cross successful replacement", "[xr][simulator][lifecycle]") {
        auto runtime = Runtime();
        const std::array steps{runtime->Controls()};
        REQUIRE(runtime->SetControls(Event(XRSessionEvent::FocusLost)).HasValue());
        REQUIRE(runtime->LoadScenario(Scenario(steps)).HasValue());
        REQUIRE(runtime->Step(Cutoff(1)).HasValue());
        REQUIRE(runtime->Snapshot().session.state == XRSessionState::Focused);
        REQUIRE(runtime->SetControls(Event(XRSessionEvent::FocusLost)).HasValue());
        REQUIRE(runtime->Replay().HasValue());
        REQUIRE(runtime->Pause().HasValue());
        REQUIRE(runtime->Step(Cutoff(1)).HasValue());
        REQUIRE(runtime->Snapshot().session.state == XRSessionState::Focused);
    }

    TEST_CASE("Simulator prepared step tracking and interaction recording allocate no C++ storage", "[xr][simulator][allocation]") {
        auto runtime = Runtime();
        REQUIRE(runtime->ArmCapture({.maximumSteps = 2}).HasValue());
        const auto cutoff = Cutoff(1);
        const auto before = Horo::Tests::AllocationProbe::Count();
        const auto advanced = runtime->Step(cutoff);
        const auto after = Horo::Tests::AllocationProbe::Count();
        REQUIRE(advanced.HasValue());
        REQUIRE(advanced.Value().consumed);
        REQUIRE(after == before);
        REQUIRE(runtime->Tracking() != nullptr);
        REQUIRE(runtime->Snapshot().capture.steps == 1);
    }

    TEST_CASE("Simulator anatomical hands use canonical joint publication and loss fencing", "[xr][simulator][hands]") {
        auto runtime = Runtime();
        auto controls = runtime->Controls();
        controls.sourceCount = 4;
        controls.sources[3] = {XRTrackedDeviceRole::LeftHand, XRTrackedPoseKind::Palm, XRTrackedDeviceState::Tracked, {}};
        controls.jointCount = 1;
        controls.joints[0] = {XRHandedness::Left, XRHandJoint::Palm, {}, 0.01F};
        REQUIRE(runtime->SetControls(controls).HasValue());
        REQUIRE(runtime->Step(Cutoff(1)).HasValue());
        const auto *tracking = runtime->Tracking();
        REQUIRE(tracking != nullptr);
        REQUIRE(tracking->HandJoints().size() == 1);
        const auto retained = *tracking;
        const auto device = tracking->HandJoints()[0].device;
        REQUIRE(
            QueryXRHandJoint(retained, device, XRHandJoint::Palm, retained.Session(), retained.Revision(), retained.WorldOriginRevision())
                .HasValue());
        controls.jointCount = 0;
        controls.sources[3].state = XRTrackedDeviceState::TrackingLost;
        controls.sources[3].pose.positionValid = false;
        controls.sources[3].pose.orientationValid = false;
        REQUIRE(runtime->SetControls(controls).HasValue());
        REQUIRE(runtime->Step(Cutoff(2)).HasValue());
        REQUIRE(runtime->Tracking()->HandJoints().empty());
        REQUIRE(QueryXRHandJoint(retained, device, XRHandJoint::Palm, retained.Session(), runtime->Tracking()->Revision(),
                                 retained.WorldOriginRevision())
                    .HasError());
    }

    TEST_CASE("Simulator replay fences each hand space across a one-sided reconnect", "[xr][simulator][hands][spaces]") {
        using enum XRTrackedDeviceRole;
        auto runtime = Runtime();
        auto both = runtime->Controls();
        both.sourceCount = 5;
        both.sources[3] = {LeftHand, XRTrackedPoseKind::Palm, XRTrackedDeviceState::Tracked, {}};
        both.sources[4] = {RightHand, XRTrackedPoseKind::Palm, XRTrackedDeviceState::Tracked, {}};
        both.jointCount = 3;
        both.joints[0] = {XRHandedness::Left, XRHandJoint::Palm, {}, 0.01F};
        both.joints[1] = {XRHandedness::Left, XRHandJoint::IndexTip, {}, 0.01F};
        both.joints[2] = {XRHandedness::Right, XRHandJoint::Palm, {}, 0.01F};
        auto rightOnly = both;
        rightOnly.sources[3].state = XRTrackedDeviceState::Disconnected;
        rightOnly.sources[3].pose.positionValid = false;
        rightOnly.sources[3].pose.orientationValid = false;
        rightOnly.jointCount = 1;
        rightOnly.joints[0] = both.joints[2];
        const std::array steps{both, rightOnly, both};
        REQUIRE(runtime->LoadScenario(Scenario(steps)).HasValue());
        REQUIRE(runtime->Replay().HasValue());
        REQUIRE(runtime->Tick(Cutoff(1)).Value().consumed);
        REQUIRE(runtime->Tracking());
        const auto initial = *runtime->Tracking();
        const auto joints = initial.HandJoints();
        REQUIRE(joints.size() == 3);
        REQUIRE(initial.Poses().size() == 5);
        const auto left = joints[0].sample->Source().id;
        const auto tip = joints[1].sample->Source().id;
        const auto right = joints[2].sample->Source().id;
        CHECK(left == tip);
        CHECK(left != right);
        for (const auto &pose : initial.Poses()) {
            const auto source = pose.sample.Source().id;
            if (pose.kind == XRTrackedPoseKind::Palm) {
                CHECK(source == (pose.device == joints[0].device ? left : right));
            } else {
                CHECK(source != left);
                CHECK(source != right);
            }
        }

        REQUIRE(runtime->Tick(Cutoff(2)).Value().consumed);
        REQUIRE(runtime->Tracking());
        REQUIRE(runtime->Tracking()->HandJoints().size() == 1);
        CHECK(runtime->Tracking()->HandJoints().front().sample->Source().id == right);
        REQUIRE(runtime->Tick(Cutoff(3)).Value().consumed);
        REQUIRE(runtime->Tracking());
        const auto restored = runtime->Tracking()->HandJoints();
        REQUIRE(restored.size() == 3);
        for (const auto index : {0U, 1U}) {
            const auto oldSlot = joints[index].sample->Source().id.slot;
            const auto slot = restored[index].sample->Source().id.slot;
            CHECK(slot.index == oldSlot.index);
            CHECK(slot.generation == oldSlot.generation + 1);
            CHECK(slot.generation == restored[index].device.slot.generation);
        }
        CHECK(restored[2].sample->Source().id == right);
    }

    /** @brief Reads one complete canonical cutoff in head, left grip/aim, right grip/aim order. */
    std::array<XRCoordinateSpace, 5> SimulatedPoseSources(const XRSimulatorRuntime &runtime) {
        using enum XRTrackedDeviceRole;
        constexpr std::array routes{std::pair{Head, XRTrackedPoseKind::Head}, std::pair{LeftController, XRTrackedPoseKind::Grip},
                                    std::pair{LeftController, XRTrackedPoseKind::Aim}, std::pair{RightController, XRTrackedPoseKind::Grip},
                                    std::pair{RightController, XRTrackedPoseKind::Aim}};
        const auto *tracking = runtime.Tracking();
        REQUIRE(tracking);
        const auto devices = tracking->Devices();
        std::array<XRCoordinateSpace, routes.size()> sources;
        for (std::size_t index = 0; index < routes.size(); ++index) {
            const auto &[role, kind] = routes[index];
            const auto device = std::ranges::find(devices, role, &XRTrackedDeviceRecord::role);
            REQUIRE(device != devices.end());
            const auto pose =
                QueryXRTrackedPose(*tracking, device->id, kind, tracking->Session(), tracking->Revision(), tracking->WorldOriginRevision());
            REQUIRE(pose.HasValue());
            sources[index] = pose.Value().Source();
        }
        return sources;
    }

    TEST_CASE("Simulator keeps exact head and controller pose space identities across cutoffs and reconnect",
              "[xr][simulator][runtime][spaces]") {
        using enum XRTrackedDeviceState;
        auto runtime = Runtime();
        auto controls = runtime->Controls();
        controls.sourceCount = 5;
        controls.sources[3] = controls.sources[2];
        controls.sources[2] = {XRTrackedDeviceRole::LeftController, XRTrackedPoseKind::Aim, Tracked, {}};
        controls.sources[4] = {XRTrackedDeviceRole::RightController, XRTrackedPoseKind::Aim, Tracked, {}};
        REQUIRE(runtime->SetControls(controls).HasValue());
        REQUIRE(runtime->Step(Cutoff(1)).Value().consumed);
        const auto initial = SimulatedPoseSources(*runtime);
        CHECK(initial[0].kind == XRSpaceKind::View);
        for (std::size_t index = 1; index < initial.size(); ++index) {
            const auto earlier = std::span{initial}.first(index);
            CHECK(initial[index].kind == XRSpaceKind::Action);
            CHECK(std::ranges::find(earlier, initial[index].id, &XRCoordinateSpace::id) == earlier.end());
        }
        REQUIRE(runtime->Step(Cutoff(2)).Value().consumed);
        CHECK(SimulatedPoseSources(*runtime) == initial);

        auto disconnected = controls;
        for (const std::size_t index : {1U, 2U}) {
            auto &source = disconnected.sources[index];
            source.state = Disconnected;
            source.pose.positionValid = false;
            source.pose.orientationValid = false;
        }
        REQUIRE(runtime->SetControls(disconnected).HasValue());
        REQUIRE(runtime->Step(Cutoff(3)).Value().consumed);
        REQUIRE(runtime->Tracking());
        CHECK(runtime->Tracking()->Poses().size() == 3);
        REQUIRE(runtime->SetControls(controls).HasValue());
        REQUIRE(runtime->Step(Cutoff(4)).Value().consumed);
        const auto reconnected = SimulatedPoseSources(*runtime);
        for (const std::size_t index : {1U, 2U}) {
            CHECK(reconnected[index].id.slot.index == initial[index].id.slot.index);
            CHECK(reconnected[index].id.slot.generation == initial[index].id.slot.generation + 1);
        }
        CHECK(reconnected[0] == initial[0]);
        CHECK(reconnected[3] == initial[3]);
        CHECK(reconnected[4] == initial[4]);
    }

    TEST_CASE("Simulator Head tracking loss normalizes source activity independently from live controller poses",
              "[xr][simulator][runtime]") {
        auto runtime = Runtime();
        REQUIRE(runtime->Step(Cutoff(1)).HasValue());
        auto controls = runtime->Controls();
        controls.sources[0].state = XRTrackedDeviceState::TrackingLost;
        controls.sources[0].pose.positionValid = false;
        controls.sources[0].pose.orientationValid = false;
        REQUIRE(runtime->SetControls(controls).HasValue());
        const auto advanced = runtime->Step(Cutoff(2));
        INFO((advanced.HasError() ? advanced.ErrorValue().message : "success"));
        REQUIRE(advanced.HasValue());
        REQUIRE(advanced.Value().consumed);
        const auto *tracking = runtime->Tracking();
        REQUIRE(tracking != nullptr);
        const auto devices = tracking->Devices();
        const auto head = std::ranges::find(devices, XRTrackedDeviceRole::Head, &XRTrackedDeviceRecord::role);
        const auto controller = std::ranges::find(devices, XRTrackedDeviceRole::LeftController, &XRTrackedDeviceRecord::role);
        REQUIRE(head != devices.end());
        REQUIRE(head->state == XRTrackedDeviceState::TrackingLost);
        REQUIRE(controller != devices.end());
        REQUIRE(controller->state == XRTrackedDeviceState::Tracked);
        REQUIRE(QueryXRTrackedPose(*tracking, head->id, XRTrackedPoseKind::Head, tracking->Session(), tracking->Revision(),
                                   tracking->WorldOriginRevision())
                    .HasError());
        REQUIRE(QueryXRTrackedPose(*tracking, controller->id, XRTrackedPoseKind::Grip, tracking->Session(), tracking->Revision(),
                                   tracking->WorldOriginRevision())
                    .HasValue());
    }
}  // namespace
