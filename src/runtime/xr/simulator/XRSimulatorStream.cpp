#include "XRSimulatorState.h"

#include <algorithm>
#include <limits>
#include <memory>

namespace Horo::XR {
    namespace {
        template <class Type> Type Value(const std::uint64_t value) {
            const auto made = Type::Create(value);
            HORO_INVARIANT(made.HasValue());
            return made.Value();
        }

        void Components(const XRSimulatorPose &pose, XRPoseDescriptor &descriptor) {
            using enum Horo::XR::XRTrackingLossState;
            if (pose.positionValid)
                descriptor.components.positionMeters = {pose.position, XRPoseComponentValidity::Tracked};
            if (pose.orientationValid)
                descriptor.components.orientation = {pose.orientation, XRPoseComponentValidity::Tracked};
            if (pose.positionValid || pose.orientationValid)
                descriptor.components.confidence = XRTrackingConfidence::High;
            if (pose.positionValid && pose.orientationValid)
                descriptor.components.loss = None;
            else if (pose.positionValid)
                descriptor.components.loss = OrientationLost;
            else if (pose.orientationValid)
                descriptor.components.loss = PositionLost;
        }

        XRPoseDescriptor Pose(const XRSimulatorPose &pose, const XRSessionId &session, const std::uint64_t time,
                              const XRSimulationTime simulation, const bool presentation, const bool head) {
            using enum Horo::XR::XRSpaceKind;
            const auto origin = Value<XRWorldOriginRevision>(1);
            XRPoseDescriptor descriptor{.session = session,
                                        .source = {{session, {1, 1}}, head ? View : Action, origin},
                                        .target = {{session, {2, 1}}, Local, origin},
                                        .purpose = presentation ? XRPosePurpose::PresentationPrediction : XRPosePurpose::SimulationInput,
                                        .time = {.runtimeSample = Value<XRRuntimeTime>(time)}};
            if (presentation)
                descriptor.time.renderPrediction = Value<XRRenderPredictionTime>(time + 1);
            else
                descriptor.time.simulation = simulation;
            Components(pose, descriptor);
            return descriptor;
        }

        const XRTrackedDeviceRecord *Device(const std::span<const XRTrackedDeviceRecord> devices, const XRTrackedDeviceRole role) noexcept {
            const auto found = std::ranges::find(devices, role, &XRTrackedDeviceRecord::role);
            return found == devices.end() ? nullptr : std::to_address(found);
        }

        /** @brief Palm and joint samples share their hand's space. The joint enum identifies the anatomical point. */
        XRSpaceId HandSpace(const XRTrackedDeviceRecord &device) noexcept {
            // View, Local and the four controller routes own the first six of the simulator's eight spaces.
            const auto slot = device.role == XRTrackedDeviceRole::LeftHand ? 7U : 8U;
            return {device.id.session, {slot, device.id.slot.generation}};
        }

        XRFakeActionKind FakeKind(const XRTrackedActionKind kind) noexcept {
            using enum Horo::XR::XRFakeActionKind;
            constexpr std::array values{Boolean, Float, Vector2};
            return values[static_cast<std::size_t>(kind)];
        }

        bool SourceActive(const XRSimulatorSource &source) noexcept {
            if (source.role == XRTrackedDeviceRole::Head)
                return source.pose.positionValid || source.pose.orientationValid;
            return source.state != XRTrackedDeviceState::Disconnected;
        }

        /** @brief Simulator scalar bindings always have an authored controller pose route. */
        bool HasTrackedController(const XRSimulatorStep &step, const XRTrackedDeviceRole role) noexcept {
            return std::ranges::any_of(std::span{step.sources}.first(step.sourceCount), [role](const XRSimulatorSource &source) {
                return source.role == role && source.state == XRTrackedDeviceState::Tracked;
            });
        }

        XRTrackingState State(const std::span<const XRTrackedDeviceRecord> devices) noexcept {
            return std::ranges::any_of(devices,
                                       [](const auto &device) {
                return device.state == XRTrackedDeviceState::Tracked;
            })
                       ? XRTrackingState::Active
                       : XRTrackingState::TrackingLost;
        }

        XRSimulatorStep Event(const XRSessionEvent event) {
            XRSimulatorStep step;
            step.event = event;
            step.executeFrame = false;
            step.shouldRender = false;
            step.deltaNanoseconds = 0;
            return step;
        }
    }  // namespace

    Result<XRFakeStep> XRSimulatorRuntime::Impl::Compile(const XRSimulatorStep &step, const std::uint64_t nextTime) const {
        const auto session = host.Snapshot().session;
        XRFakeStep result{.event = step.event,
                          .executeFrame = step.executeFrame,
                          .shouldRender = step.shouldRender,
                          .failure = step.failure};
        if (!step.executeFrame)
            return Result<XRFakeStep>::Success(result);
        result.prediction = Value<XRRenderPredictionTime>(nextTime + 1);
        result.actionSampleTime = Value<XRRuntimeTime>(nextTime);
        result.viewCount = step.viewCount;
        for (std::size_t index = 0; index < step.viewCount; ++index) {
            const auto sample = XRPoseSample::Create(Pose(step.views[index], session, nextTime, {}, true, true), session,
                                                     Value<XRWorldOriginRevision>(1));
            if (sample.HasError())
                return Result<XRFakeStep>::Failure(sample.ErrorValue());
            result.views[index] = sample.Value();
        }
        result.actionCount = step.actionCount;
        for (std::size_t index = 0; index < step.actionCount; ++index) {
            const auto &action = step.actions[index];
            const bool active = action.active && HasTrackedController(step, action.role);
            const auto value = active ? std::array{action.x, action.y} : std::array<float, 2>{};
            result.actions[index] = {{session, {action.bindingIndex + 1, 1}}, FakeKind(action.kind), value, active};
        }
        return Result<XRFakeStep>::Success(result);
    }

    Result<void> XRSimulatorRuntime::Impl::Disconnect(const XRSimulatorStep &step) {
        const auto session = host.Snapshot().session;
        for (const auto &source : std::span{step.sources}.first(step.sourceCount)) {
            if (source.state != XRTrackedDeviceState::Disconnected)
                continue;
            const auto *device = Device(host.Devices(), source.role);
            if (!device)
                continue;
            const auto changed = host.ObserveDevice(session, source.role, XRTrackedDeviceState::Disconnected, device->capabilities);
            if (changed.HasError())
                return Result<void>::Failure(changed.ErrorValue());
        }
        return Result<void>::Success();
    }

    Result<void> XRSimulatorRuntime::Impl::Publish(const XRSimulatorStep &step, const XRFakeOutcome &outcome) {
        if (!outcome.session.admitsActions) {
            // Retire disconnected devices while this sample is still admitted, without publishing unfocused input.
            auto disconnected = Disconnect(step);
            host.RevokeTracking();
            return disconnected;
        }
        const auto session = outcome.session.session;
        std::array<RuntimeInternal::TrackingSourceEvidence, XRSimulatorHardLimits::MaximumSources> sources;
        for (std::size_t index = 0; index < step.sourceCount; ++index) {
            const auto &source = step.sources[index];
            sources[index] = {source.role, source.kind, SourceActive(source),
                              Pose(source.pose, session, time, simulationTime, false, source.role == XRTrackedDeviceRole::Head)};
        }
        if (auto observed = host.ObserveSources(session, {outcome.actionSampleTime, simulationTime, {}},
                                                std::span{sources}.first(step.sourceCount));
            observed.HasError())
            return observed;
        if (auto disconnected = Disconnect(step); disconnected.HasError())
            return disconnected;
        return PublishRecords(step, outcome, sources);
    }

    Result<void> XRSimulatorRuntime::Impl::PublishRecords(
        const XRSimulatorStep &step, const XRFakeOutcome &outcome,
        const std::array<RuntimeInternal::TrackingSourceEvidence, XRSimulatorHardLimits::MaximumSources> &sources) {
        const auto session = outcome.session.session;
        const auto origin = Value<XRWorldOriginRevision>(1);
        std::array<RuntimeInternal::TrackingPoseEvidence, XRSimulatorHardLimits::MaximumSources> poses;
        std::size_t count{};
        for (std::size_t index = 0; index < step.sourceCount; ++index) {
            const auto &source = step.sources[index];
            const auto *device = Device(host.Devices(), source.role);
            if (!device || source.state != XRTrackedDeviceState::Tracked)
                continue;
            auto pose = sources[index].pose;
            using enum XRTrackedDeviceRole;
            if (source.role == LeftController || source.role == RightController) {
                constexpr std::uint32_t firstControllerPoseSlot = 3;  // View and Local own slots 1 and 2.
                const auto handOffset = source.role == RightController ? 2U : 0U;
                const auto poseOffset = source.kind == XRTrackedPoseKind::Aim ? 1U : 0U;
                pose.source.id.slot = {firstControllerPoseSlot + handOffset + poseOffset, device->id.slot.generation};
            } else if (source.role == LeftHand || source.role == RightHand) {
                pose.source.id = HandSpace(*device);
            }
            poses[count++] = {device->id, source.kind, pose};
        }
        std::array<XRTrackedActionRecord, XRFakeLimits::MaximumActions> actions{};
        const auto actionCount = ActionRecords(step, outcome, actions);
        std::array<XRHandJointRecord, XRHandTrackingHardLimits::MaximumJoints> joints{};
        if (auto result = JointRecords(step, joints); result.HasError())
            return result;
        const RuntimeInternal::TrackingPublicationRequest request{{outcome.actionSampleTime, simulationTime, {}},
                                                                  origin,
                                                                  XRTrackingFocusState::Focused,
                                                                  outcome.session.state == XRSessionState::Focused
                                                                      ? XRTrackingVisibilityState::Visible
                                                                      : XRTrackingVisibilityState::Hidden,
                                                                  State(host.Devices()),
                                                                  activeBindings.revision,
                                                                  std::span{poses}.first(count),
                                                                  std::span{actions}.first(actionCount),
                                                                  std::span{joints}.first(step.jointCount)};
        return host.Publish(session, request);
    }

    std::size_t XRSimulatorRuntime::Impl::ActionRecords(const XRSimulatorStep &step, const XRFakeOutcome &outcome,
                                                        std::array<XRTrackedActionRecord, XRFakeLimits::MaximumActions> &records) const {
        std::size_t count{};
        for (std::size_t index = 0; index < step.actionCount; ++index) {
            const auto &action = step.actions[index];
            const auto *device = Device(host.Devices(), action.role);
            if (!device)
                continue;
            const auto &actual = outcome.actions[index];
            records[count++] = {device->id, action.bindingIndex, action.kind, actual.active, actual.value[0], actual.value[1]};
        }
        return count;
    }

    Result<void> XRSimulatorRuntime::Impl::JointRecords(
        const XRSimulatorStep &step, std::array<XRHandJointRecord, XRHandTrackingHardLimits::MaximumJoints> &records) const {
        const auto session = host.Snapshot().session;
        const auto origin = Value<XRWorldOriginRevision>(1);
        for (std::size_t index = 0; index < step.jointCount; ++index) {
            const auto &joint = step.joints[index];
            const auto role = joint.hand == XRHandedness::Left ? XRTrackedDeviceRole::LeftHand : XRTrackedDeviceRole::RightHand;
            const auto *device = Device(host.Devices(), role);
            if (!device)
                return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
            auto pose = Pose(joint.pose, session, time, simulationTime, false, false);
            pose.source.id = HandSpace(*device);
            const auto sample = XRPoseSample::Create(pose, session, origin);
            if (sample.HasError())
                return Result<void>::Failure(sample.ErrorValue());
            records[index] = {device->id, joint.hand, joint.joint, sample.Value(), joint.radiusMeters};
        }
        return Result<void>::Success();
    }

    Result<XRSimulatorAdvance> XRSimulatorRuntime::Impl::Advance(const XRSimulatorCutoff hostCutoff) {
        if (hostCutoff.serial == 0 || hostCutoff.serial <= cutoff || !hostCutoff.simulation.IsValid() ||
            hostCutoff.simulation < simulationTime)
            return Result<XRSimulatorAdvance>::Failure(MakeError(XRErrors::TimeDomainIncompatible));
        if (auto bindings = CheckBindings(); bindings.HasError()) {
            host.RevokeTracking();
            playback = XRSimulatorPlayback::Failed;
            EndCapture(XRSimulatorCaptureState::Partial);
            return Result<XRSimulatorAdvance>::Failure(bindings.ErrorValue());
        }
        if (ReplayExhausted()) {
            playback = XRSimulatorPlayback::Paused;
            host.RevokeTracking();
            return Result<XRSimulatorAdvance>::Success({.cursor = cursor, .relativeNanoseconds = time});
        }
        const auto step = [this] {
            if (replay)
                return scenario->Steps()[cursor];
            return pendingEvent ? Event(*pendingEvent) : controls;
        }();
        return Consume(step, hostCutoff);
    }

    Result<XRSimulatorAdvance> XRSimulatorRuntime::Impl::Consume(const XRSimulatorStep &step, const XRSimulatorCutoff hostCutoff) {
        if (auto bindings = ValidateControlBindings(step, activeBindings); bindings.HasError())
            return Result<XRSimulatorAdvance>::Failure(bindings.ErrorValue());
        if (constexpr auto maximum = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) - 1;
            step.deltaNanoseconds > maximum - time)
            return Result<XRSimulatorAdvance>::Failure(MakeError(XRErrors::CapacityExceeded));
        const auto nextTime = time + step.deltaNanoseconds;
        const auto compiled = Compile(step, nextTime);
        if (compiled.HasError())
            return Result<XRSimulatorAdvance>::Failure(compiled.ErrorValue());
        const auto stepped = host.Step(host.Snapshot().session, compiled.Value());
        if (stepped.HasError())
            return Result<XRSimulatorAdvance>::Failure(stepped.ErrorValue());
        const auto &actual = stepped.Value();
        if (!actual.consumed) {
            host.RevokeTracking();
            EndCapture(XRSimulatorCaptureState::Partial);
            playback = XRSimulatorPlayback::Failed;
            return Result<XRSimulatorAdvance>::Success({actual, false, cursor, time});
        }
        return CommitConsumption(step, hostCutoff, actual, nextTime);
    }

    Result<XRSimulatorAdvance> XRSimulatorRuntime::Impl::CommitConsumption(const XRSimulatorStep &step, const XRSimulatorCutoff hostCutoff,
                                                                           const XRFakeOutcome &actual, const std::uint64_t nextTime) {
        time = nextTime;
        cutoff = hostCutoff.serial;
        simulationTime = hostCutoff.simulation;
        ++cursor;
        Record(step);
        if (!replay) {
            if (step.executeFrame) {
                controls.event.reset();
                controls.failure = XRFakeFailure::None;
            } else {
                pendingEvent.reset();
            }
        }
        if (actual.status == XRFrameStatus::Ok && step.executeFrame)
            if (auto published = Publish(step, actual); published.HasError()) {
                playback = XRSimulatorPlayback::Failed;
                EndCapture(XRSimulatorCaptureState::Partial);
                host.RevokeTracking();
                return Result<XRSimulatorAdvance>::Failure(published.ErrorValue());
            }
        // A replay can finish exactly as recorded by consuming Idle or terminal loss.
        if (replay && scenario && cursor == scenario->Steps().size())
            EndCapture(scenario->Complete() ? XRSimulatorCaptureState::Complete : XRSimulatorCaptureState::Partial);
        // Idle withdraws the published session, so only replacement can admit further simulator steps.
        if (actual.session.state == XRSessionState::Inactive || actual.session.state == XRSessionState::Lost) {
            playback = actual.session.state == XRSessionState::Inactive ? XRSimulatorPlayback::Stopped : XRSimulatorPlayback::Failed;
            EndCapture(XRSimulatorCaptureState::Partial);
        }
        return Result<XRSimulatorAdvance>::Success({actual, true, cursor, time});
    }
}  // namespace Horo::XR
