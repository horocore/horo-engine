#include "XRTrackingPublication.h"
#include "Horo/XR/XRErrors.h"
#include "support/AllocationProbe.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <thread>

namespace Horo::XR::RuntimeInternal {
    namespace {
        template <typename Type> Type Value(const std::uint64_t value) {
            const auto made = Type::Create(value);
            REQUIRE(made.HasValue());
            return made.Value();
        }

        struct Resources final : IXRSessionResources {
            XRTrackingPublication *tracking{};
            bool hands{};

            Result<void> Prepare(XRSessionPreparation stage, const XRSessionId &candidate, const XRFeaturePlan &) override {
                if (stage == XRSessionPreparation::InputAndUi)
                    return tracking->Bind(candidate, {3, 5, 1, hands ? XRHandTrackingHardLimits::MaximumJoints : 0},
                                          Value<XRWorldOriginRevision>(1));
                return Result<void>::Success();
            }

            void Release(XRSessionPreparation stage, const XRSessionId &session) noexcept override {
                if (stage == XRSessionPreparation::InputAndUi)
                    tracking->Close(session);
            }
        };

        struct PublicationFixture final {
            Resources resources;
            XRSessionLifecycle lifecycle{resources};
            XRTrackingPublication owner{lifecycle};
            XRSessionId session;
            XRTrackedDeviceCapabilities capabilities;

            explicit PublicationFixture(const bool hands = false) {
                resources.tracking = &owner;
                resources.hands = hands;
                XRCapabilityDescriptor descriptor{.system = {Value<XRRuntimeGeneration>(1), {0, 1}},
                                                  .revision = Value<XRCapabilityRevision>(1),
                                                  .limits = {.maximumViews = 2,
                                                             .maximumSpaces = 8,
                                                             .maximumActions = 8,
                                                             .maximumDevices = 4}};
                descriptor.states.fill(XRCapabilityState::Available);
                const auto evidence = XRCapabilitySnapshot::Create(descriptor);
                REQUIRE(evidence.HasValue());
                const std::array handFeature{
                    XRFeatureRequest{XRCapability::HandTracking, XRFeatureRequirementKind::Optional, XRFeatureFallback::Disable}};
                const auto plan = NegotiateXRFeatures(evidence.Value(), descriptor.system, descriptor.revision,
                                                      {.profile = XRFeatureProfile::Projection1_0,
                                                       .requestedLimits = {.maximumViews = 2,
                                                                           .maximumSpaces = 3,
                                                                           .maximumActions = 8,
                                                                           .maximumDevices = 3},
                                                       .features = hands ? std::span<const XRFeatureRequest>{handFeature}
                                                                         : std::span<const XRFeatureRequest>{}});
                REQUIRE(plan.plan.has_value());
                const auto activated = lifecycle.Activate(evidence.Value(), descriptor.system, descriptor.revision, *plan.plan);
                REQUIRE(activated.HasValue());
                session = activated.Value();
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::Started).HasValue());
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::BecameVisible).HasValue());
                REQUIRE(lifecycle.ApplyEvent(session, XRSessionEvent::BecameFocused).HasValue());
                capabilities.values[static_cast<std::size_t>(XRTrackedDeviceCapability::GripPose)] = true;
            }

            ~PublicationFixture() {
                lifecycle.Shutdown();
            }

            TrackingPublicationRequest Request(std::span<const XRTrackedActionRecord> actions = {}) const {
                return {{Value<XRRuntimeTime>(100), Value<XRSimulationTime>(80), {}},
                        Value<XRWorldOriginRevision>(1),
                        XRTrackingFocusState::Focused,
                        XRTrackingVisibilityState::Visible,
                        XRTrackingState::Active,
                        1,
                        {},
                        actions};
            }

            TrackingSourceEvidence Source(const XRTrackedDeviceRole role, const bool active = true) const {
                const bool head = role == XRTrackedDeviceRole::Head;
                XRPoseDescriptor pose{session,
                                      {{session, {head ? 1U : 2U, 1}},
                                       head ? XRSpaceKind::View : XRSpaceKind::Action,
                                       Value<XRWorldOriginRevision>(1)},
                                      {{session, {0, 1}}, XRSpaceKind::Local, Value<XRWorldOriginRevision>(1)},
                                      XRPosePurpose::SimulationInput,
                                      Request().time,
                                      {}};
                if (active) {
                    pose.components.positionMeters = {Math::Vec3{1.0F, 2.0F, 3.0F}, XRPoseComponentValidity::Tracked};
                    pose.components.orientation = {Math::Quaternion::Identity(), XRPoseComponentValidity::Tracked};
                    pose.components.confidence = XRTrackingConfidence::High;
                    pose.components.loss = XRTrackingLossState::None;
                }
                return {role, head ? XRTrackedPoseKind::Head : XRTrackedPoseKind::Grip, active, pose};
            }
        };
    }  // namespace

    TEST_CASE("XRRuntime joins native source observations to the sole device issuer without allocation", "[xr][tracking-owner]") {
        PublicationFixture fixture;
        const std::array sources{fixture.Source(XRTrackedDeviceRole::Head), fixture.Source(XRTrackedDeviceRole::LeftController)};
        const auto time = fixture.Request().time;
        const auto before = Tests::AllocationProbe::Count();
        const auto observed = fixture.owner.ObserveSources(time, sources);
        const auto after = Tests::AllocationProbe::Count();
        REQUIRE(observed.HasValue());
        CHECK(after == before);
        REQUIRE(fixture.owner.Devices().size() == 2);
        const auto head = fixture.owner.Devices()[0];
        const auto left = fixture.owner.Devices()[1];
        CHECK(head.id.session == fixture.session);
        CHECK(head.role == XRTrackedDeviceRole::Head);
        CHECK(head.capabilities.Has(XRTrackedDeviceCapability::HeadPose));
        CHECK(left.role == XRTrackedDeviceRole::LeftController);
        CHECK(left.capabilities.Has(XRTrackedDeviceCapability::GripPose));
        CHECK_FALSE(left.capabilities.Has(XRTrackedDeviceCapability::AimPose));
        const std::array poses{TrackingPoseEvidence{head.id, sources[0].kind, sources[0].pose},
                               TrackingPoseEvidence{left.id, sources[1].kind, sources[1].pose}};
        const std::array actions{XRTrackedActionRecord{left.id, 0, XRTrackedActionKind::Boolean, true, 1.0F, 0.0F}};
        auto request = fixture.Request(actions);
        request.poses = poses;
        REQUIRE(fixture.owner.Publish(request).HasValue());
        REQUIRE(fixture.owner.Current() != nullptr);
        CHECK(fixture.owner.Current()->Devices()[1].id == left.id);
        CHECK(fixture.owner.Current()->Actions().front().device == left.id);
    }

    TEST_CASE("XRRuntime absent and inactive sources do not fabricate presence or reconnect generations", "[xr][tracking-owner]") {
        PublicationFixture fixture;
        const std::array absent{fixture.Source(XRTrackedDeviceRole::Head, false),
                                fixture.Source(XRTrackedDeviceRole::LeftController, false)};
        REQUIRE(fixture.owner.ObserveSources(fixture.Request().time, absent).HasValue());
        CHECK(fixture.owner.Devices().empty());
        const std::array active{fixture.Source(XRTrackedDeviceRole::LeftController)};
        REQUIRE(fixture.owner.ObserveSources(fixture.Request().time, active).HasValue());
        REQUIRE(fixture.owner.Devices().size() == 1);
        const auto identity = fixture.owner.Devices().front().id;
        REQUIRE(fixture.owner.ObserveSources(fixture.Request().time, absent).HasValue());
        REQUIRE(fixture.owner.Devices().size() == 1);
        CHECK(fixture.owner.Devices().front().id == identity);
        CHECK(fixture.owner.Devices().front().state == XRTrackedDeviceState::TrackingLost);
        CHECK(fixture.owner.Devices().front().capabilities.Has(XRTrackedDeviceCapability::GripPose));
        REQUIRE(fixture.owner.ObserveSources(fixture.Request().time, active).HasValue());
        CHECK(fixture.owner.Devices().front().id == identity);
        CHECK(fixture.owner.Devices().front().state == XRTrackedDeviceState::Tracked);
    }

    TEST_CASE("XRRuntime issues a stable hand source from located joints without synthesizing a Palm pose", "[xr][tracking-owner]") {
        PublicationFixture fixture{true};
        const auto request = fixture.Request();
        const auto pose = fixture.Source(XRTrackedDeviceRole::Head).pose;
        std::array hands{TrackingHandSourceEvidence{XRHandedness::Left, XRHandJoint::IndexTip, pose, true}};
        const auto before = Tests::AllocationProbe::Count();
        const auto observed = fixture.owner.ObserveSources(request.time, {}, hands);
        const auto after = Tests::AllocationProbe::Count();
        REQUIRE(observed.HasValue());
        CHECK(after == before);
        REQUIRE(fixture.owner.Devices().size() == 1);
        const auto hand = fixture.owner.Devices().front();
        CHECK(hand.state == XRTrackedDeviceState::Tracked);
        CHECK(hand.capabilities.Has(XRTrackedDeviceCapability::HandJoints));
        CHECK(hand.capabilities.Has(XRTrackedDeviceCapability::PalmPose));
        const auto tip = XRPoseSample::Create(pose, fixture.session, request.origin);
        REQUIRE(tip.HasValue());
        const std::array joints{XRHandJointRecord{hand.id, XRHandedness::Left, XRHandJoint::IndexTip, tip.Value(), 0.01F}};
        auto publication = request;
        publication.handJoints = joints;
        REQUIRE(fixture.owner.Publish(publication).HasValue());
        const auto *current = fixture.owner.Current();
        REQUIRE(current);
        CHECK(current->Poses().empty());
        REQUIRE(current->HandJoints().size() == 1);
        CHECK(current->HandJoints()[0].joint == XRHandJoint::IndexTip);

        hands[0].joint = XRHandJoint::Palm;
        REQUIRE(fixture.owner.ObserveSources(request.time, {}, hands).HasValue());
        CHECK(fixture.owner.Devices().front().id == hand.id);
        REQUIRE(fixture.owner.ObserveSources(request.time, {}).HasValue());
        CHECK(fixture.owner.Devices().front().state == XRTrackedDeviceState::TrackingLost);
        CHECK(fixture.owner.Devices().front().id == hand.id);
        hands[0].joint = XRHandJoint::ThumbTip;
        REQUIRE(fixture.owner.ObserveSources(request.time, {}, hands).HasValue());
        CHECK(fixture.owner.Devices().front() == hand);
    }

    TEST_CASE("XRRuntime rejects whole hand samples from an earlier simulation cutoff", "[xr][tracking-owner][hands]") {
        PublicationFixture fixture{true};
        auto request = fixture.Request();
        auto pose = fixture.Source(XRTrackedDeviceRole::Head).pose;
        std::array hands{TrackingHandSourceEvidence{XRHandedness::Left, XRHandJoint::IndexTip, pose, true}};
        REQUIRE(fixture.owner.ObserveSources(request.time, {}, hands).HasValue());
        REQUIRE(fixture.owner.Devices().size() == 1);
        const auto device = fixture.owner.Devices().front().id;
        const auto tip = XRPoseSample::Create(pose, fixture.session, request.origin);
        REQUIRE(tip.HasValue());
        std::array joints{XRHandJointRecord{device, XRHandedness::Left, XRHandJoint::IndexTip, tip.Value(), 0.01F}};
        request.handJoints = joints;
        REQUIRE(fixture.owner.Publish(request).HasValue());
        REQUIRE(fixture.owner.Current());
        const auto sequence = fixture.owner.Current()->Sequence();

        request.time.simulation = Value<XRSimulationTime>(81);
        pose.time = request.time;
        pose.components.orientation = {};
        pose.components.confidence = XRTrackingConfidence::Low;
        pose.components.loss = XRTrackingLossState::OrientationLost;
        hands.front().pose = pose;
        REQUIRE(fixture.owner.ObserveSources(request.time, {}, hands).HasValue());
        const auto rejected = fixture.owner.Publish(request);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == XRErrors::TimeDomainIncompatible.code.Value());
        CHECK(fixture.owner.Current() == nullptr);
        CHECK(fixture.owner.Devices().front().id == device);

        const auto fresh = XRPoseSample::Create(pose, fixture.session, request.origin);
        REQUIRE(fresh.HasValue());
        joints.front().sample = fresh.Value();
        REQUIRE(fixture.owner.Publish(request).HasValue());
        const auto *current = fixture.owner.Current();
        REQUIRE(current);
        CHECK(current->Sequence() == sequence + 1);
        REQUIRE(current->HandJoints().size() == 1);
        const auto &joint = current->HandJoints().front();
        CHECK(joint.device == device);
        REQUIRE(joint.sample);
        CHECK(joint.sample->Time() == request.time);
        CHECK(joint.sample->Components().loss == XRTrackingLossState::OrientationLost);
    }

    TEST_CASE("XRRuntime validates articulated hand evidence atomically with ordinary physical sources", "[xr][tracking-owner]") {
        PublicationFixture fixture{true};
        const auto request = fixture.Request();
        const std::array original{fixture.Source(XRTrackedDeviceRole::LeftController)};
        REQUIRE(fixture.owner.ObserveSources(request.time, original).HasValue());
        const auto controller = fixture.owner.Devices().front();
        REQUIRE(fixture.owner.Publish(request).HasValue());
        const auto head = fixture.Source(XRTrackedDeviceRole::Head);
        std::array hands{TrackingHandSourceEvidence{XRHandedness::Left, XRHandJoint::IndexTip, head.pose, true},
                         TrackingHandSourceEvidence{XRHandedness::Right, XRHandJoint::IndexTip, head.pose, true}};
        SECTION("duplicate hand side") {
            hands[1].hand = hands[0].hand;
        }
        SECTION("unknown joint identity") {
            hands[1].joint = XRHandJoint::Count;
        }
        SECTION("wrong native sampling time") {
            hands[1].pose.time.runtimeSample = Value<XRRuntimeTime>(101);
        }
        SECTION("stale session") {
            ++hands[1].pose.session.slot.generation;
        }
        SECTION("valid mixed packet cannot exceed the device budget") {}
        CHECK(fixture.owner.ObserveSources(request.time, {&head, 1}, hands).HasError());
        CHECK(fixture.owner.Current() == nullptr);
        REQUIRE(fixture.owner.Devices().size() == 1);
        CHECK(fixture.owner.Devices().front() == controller);
    }

    TEST_CASE("XRRuntime invalid observation packets revoke publication without partially replacing source generations",
              "[xr][tracking-owner]") {
        PublicationFixture fixture;
        const std::array original{fixture.Source(XRTrackedDeviceRole::LeftController)};
        REQUIRE(fixture.owner.ObserveSources(fixture.Request().time, original).HasValue());
        const auto device = fixture.owner.Devices().front();
        REQUIRE(fixture.owner.Publish(fixture.Request()).HasValue());
        std::array candidate{fixture.Source(XRTrackedDeviceRole::Head), fixture.Source(XRTrackedDeviceRole::LeftController)};
        SECTION("foreign session after valid first source") {
            ++candidate[1].pose.session.slot.generation;
        }
        SECTION("stale origin") {
            candidate[1].pose.source.worldOriginRevision = Value<XRWorldOriginRevision>(2);
        }
        SECTION("duplicate observation") {
            candidate[1] = candidate[0];
        }
        SECTION("wrong role and pose meaning") {
            candidate[1].kind = XRTrackedPoseKind::Head;
        }
        SECTION("inactive source cannot carry valid stale components") {
            candidate[1].active = false;
        }
        SECTION("presentation time cannot enter the Input cutoff") {
            candidate[1].pose.time.simulation.reset();
            candidate[1].pose.time.renderPrediction = Value<XRRenderPredictionTime>(120);
        }
        CHECK(fixture.owner.ObserveSources(fixture.Request().time, candidate).HasError());
        CHECK(fixture.owner.Current() == nullptr);
        REQUIRE(fixture.owner.Devices().size() == 1);
        CHECK(fixture.owner.Devices().front() == device);
    }

    TEST_CASE("XRRuntime source observations reject foreign lanes and lost canonical session admission", "[xr][tracking-owner]") {
        PublicationFixture fixture;
        const std::array source{fixture.Source(XRTrackedDeviceRole::LeftController)};
        REQUIRE(fixture.owner.ObserveSources(fixture.Request().time, source).HasValue());
        const auto device = fixture.owner.Devices().front();
        bool rejected = false;
        std::thread foreign{[&] {
            rejected = fixture.owner.ObserveSources(fixture.Request().time, source).HasError();
        }};
        foreign.join();
        CHECK(rejected);
        CHECK(fixture.owner.Devices().front() == device);
        REQUIRE(fixture.lifecycle.ApplyEvent(fixture.session, XRSessionEvent::SessionLost).HasValue());
        CHECK(fixture.owner.ObserveSources(fixture.Request().time, source).HasError());
        CHECK(fixture.owner.Current() == nullptr);
    }

    TEST_CASE("XRRuntime tracking owner publishes exact source generations atomically without frame allocations", "[xr][tracking-owner]") {
        PublicationFixture fixture;
        const auto device =
            fixture.owner.ObserveDevice(XRTrackedDeviceRole::LeftController, XRTrackedDeviceState::TrackingLost, fixture.capabilities);
        REQUIRE(device.HasValue());
        const std::array actions{XRTrackedActionRecord{device.Value(), 0, XRTrackedActionKind::Boolean, true, 1.0F, 0.0F}};
        const auto request = fixture.Request(actions);
        const auto allocations = Tests::AllocationProbe::Count();
        const auto published = fixture.owner.Publish(request);
        const auto after = Tests::AllocationProbe::Count();
        REQUIRE(published.HasValue());
        CHECK(after == allocations);
        REQUIRE(fixture.owner.Current() != nullptr);
        CHECK(fixture.owner.Current()->Sequence() == 1);
        CHECK(fixture.owner.Current()->Actions().front().device == device.Value());
        auto stale = request;
        stale.origin = Value<XRWorldOriginRevision>(2);
        CHECK(fixture.owner.Publish(stale).HasError());
        CHECK(fixture.owner.Current() == nullptr);
        REQUIRE(fixture.owner.Publish(request).HasValue());
        CHECK(fixture.owner.Current()->Sequence() == 2);
    }

    TEST_CASE("XRRuntime rejects a tracking sample whose runtime time goes backwards", "[xr][tracking-owner]") {
        PublicationFixture fixture;
        const auto device =
            fixture.owner.ObserveDevice(XRTrackedDeviceRole::LeftController, XRTrackedDeviceState::TrackingLost, fixture.capabilities);
        REQUIRE(device.HasValue());
        const std::array actions{XRTrackedActionRecord{device.Value(), 0, XRTrackedActionKind::Boolean, true, 1.0F, 0.0F}};
        const auto accepted = fixture.Request(actions);
        REQUIRE(fixture.owner.Publish(accepted).HasValue());
        REQUIRE(fixture.owner.Current());
        const auto sequence = fixture.owner.Current()->Sequence();
        SECTION("the previous publication is withdrawn by the next input cutoff") {
            fixture.owner.Revoke();
        }
        SECTION("focus loss and return cannot reset the session clock") {
            REQUIRE(fixture.lifecycle.ApplyEvent(fixture.session, XRSessionEvent::FocusLost).HasValue());
            REQUIRE(fixture.lifecycle.ApplyEvent(fixture.session, XRSessionEvent::BecameFocused).HasValue());
        }
        auto stale = accepted;
        stale.time.runtimeSample = Value<XRRuntimeTime>(99);
        const auto rejected = fixture.owner.Publish(stale);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == XRErrors::TimeDomainIncompatible.code.Value());
        CHECK(fixture.owner.Current() == nullptr);

        // A newer observation can report distinct state at the same runtime sample time.
        auto invalid = accepted;
        invalid.time.runtimeSample = Value<XRRuntimeTime>(200);
        invalid.origin = Value<XRWorldOriginRevision>(2);
        CHECK(fixture.owner.Publish(invalid).HasError());
        REQUIRE(fixture.owner.Publish(fixture.Request()).HasValue());
        REQUIRE(fixture.owner.Current());
        CHECK(fixture.owner.Current()->Sequence() == sequence + 1);
        CHECK(fixture.owner.Current()->Actions().empty());
    }

    TEST_CASE("XRRuntime rebuilds pose capabilities after explicit disconnection only", "[xr][tracking-owner][hotplug]") {
        PublicationFixture fixture{true};
        const auto time = fixture.Request().time;
        auto grip = fixture.Source(XRTrackedDeviceRole::LeftController);
        auto aim = grip;
        aim.kind = XRTrackedPoseKind::Aim;
        const std::array sources{grip, aim};
        std::array hands{TrackingHandSourceEvidence{XRHandedness::Left, XRHandJoint::IndexTip, grip.pose, true}};
        REQUIRE(fixture.owner.ObserveSources(time, sources, hands).HasValue());
        REQUIRE(fixture.owner.Devices().size() == 2);
        const auto controller = fixture.owner.Devices().front();
        const auto hand = fixture.owner.Devices().back();
        REQUIRE(controller.capabilities.Has(XRTrackedDeviceCapability::AimPose));
        REQUIRE(hand.capabilities.Has(XRTrackedDeviceCapability::PalmPose));

        const bool disconnect = GENERATE(false, true);
        CAPTURE(disconnect);
        if (disconnect) {
            for (const auto &device : {controller, hand})
                REQUIRE(fixture.owner.ObserveDevice(device.role, XRTrackedDeviceState::Disconnected, device.capabilities).HasValue());
        }
        REQUIRE(fixture.owner.ObserveSources(time, {}).HasValue());
        REQUIRE(fixture.owner.Devices().size() == 2);
        for (const auto &device : {controller, hand}) {
            const auto &absent = fixture.owner.Devices()[device.id.slot.index];
            CHECK(absent.id == device.id);
            CHECK(absent.capabilities == device.capabilities);
            CHECK(absent.state == (disconnect ? XRTrackedDeviceState::Disconnected : XRTrackedDeviceState::TrackingLost));
        }

        hands[0].supportsPalmPose = false;
        const std::array gripOnly{grip};
        REQUIRE(fixture.owner.ObserveSources(time, gripOnly, hands).HasValue());
        const auto nextController = fixture.owner.Devices().front();
        const auto nextHand = fixture.owner.Devices().back();
        CHECK(nextController.id.slot.generation == controller.id.slot.generation + (disconnect ? 1U : 0U));
        CHECK(nextHand.id.slot.generation == hand.id.slot.generation + (disconnect ? 1U : 0U));
        CHECK(nextController.capabilities.Has(XRTrackedDeviceCapability::GripPose));
        CHECK(nextHand.capabilities.Has(XRTrackedDeviceCapability::HandJoints));
        CHECK(nextController.capabilities.Has(XRTrackedDeviceCapability::AimPose) == !disconnect);
        CHECK(nextHand.capabilities.Has(XRTrackedDeviceCapability::PalmPose) == !disconnect);
        REQUIRE(fixture.owner.ObserveSources(time, gripOnly, hands).HasValue());
        CHECK(fixture.owner.Devices().front() == nextController);
        CHECK(fixture.owner.Devices().back() == nextHand);
    }

    TEST_CASE("XRRuntime rejects conflicting space slots across devices before reconnect or publication",
              "[xr][tracking-owner][hotplug]") {
        PublicationFixture fixture{true};
        auto request = fixture.Request();
        const auto head = fixture.Source(XRTrackedDeviceRole::Head);
        const auto grip = fixture.Source(XRTrackedDeviceRole::LeftController);
        TrackingHandSourceEvidence hand{XRHandedness::Left, XRHandJoint::IndexTip, grip.pose, true};
        hand.pose.source.id.slot.index = 3;
        const auto retired = fixture.owner.ObserveDevice(grip.role, XRTrackedDeviceState::Disconnected, fixture.capabilities);
        REQUIRE(retired.HasValue());
        REQUIRE(fixture.owner.Publish(request).HasValue());

        std::array sources{head, grip};
        const auto hands = std::span{&hand, 1};
        const bool joint = GENERATE(false, true);
        CAPTURE(joint);
        auto &conflict = joint ? hand.pose : sources.back().pose;
        ++conflict.target.id.slot.generation;
        const auto observation = fixture.owner.ObserveSources(request.time, sources, hands);
        REQUIRE(observation.HasError());
        CHECK(observation.ErrorValue().code.Value() == XRErrors::CoordinateSpaceIncompatible.code.Value());
        CHECK_FALSE(fixture.owner.Current());
        REQUIRE(fixture.owner.Devices().size() == 1);
        CHECK(fixture.owner.Devices().front().id == retired.Value());
        CHECK(fixture.owner.Devices().front().state == XRTrackedDeviceState::Disconnected);

        conflict.target = head.pose.target;
        REQUIRE(fixture.owner.ObserveSources(request.time, sources, hands).HasValue());
        const auto devices = fixture.owner.Devices();
        REQUIRE(devices.size() == 3);
        CHECK(devices[0].id.slot.generation == retired.Value().slot.generation + 1);
        std::array poses{TrackingPoseEvidence{devices[0].id, grip.kind, grip.pose},
                         TrackingPoseEvidence{devices[1].id, head.kind, head.pose}};
        const auto tip = XRPoseSample::Create(hand.pose, fixture.session, request.origin);
        REQUIRE(tip.HasValue());
        const std::array joints{XRHandJointRecord{devices[2].id, hand.hand, hand.joint, tip.Value(), 0.01F}};
        request.poses = poses;
        if (joint)
            request.handJoints = joints;
        auto &aliased = poses[1].pose.source;
        const auto original = aliased;
        aliased.id = joint ? hand.pose.source.id : grip.pose.source.id;
        const auto rejected = fixture.owner.Publish(request);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == XRErrors::CoordinateSpaceIncompatible.code.Value());
        CHECK_FALSE(fixture.owner.Current());

        aliased = original;
        const auto before = Tests::AllocationProbe::Count();
        const auto published = fixture.owner.Publish(request);
        CHECK(Tests::AllocationProbe::Count() == before);
        REQUIRE(published.HasValue());
        REQUIRE(fixture.owner.Current());
        CHECK(fixture.owner.Current()->Sequence() == 2);
    }

    TEST_CASE("XRRuntime rejects older observations before reconnecting a device", "[xr][tracking-owner]") {
        using enum XRTrackedDeviceRole;
        PublicationFixture fixture;
        REQUIRE(fixture.owner.ObserveDevice(LeftController, XRTrackedDeviceState::Disconnected, fixture.capabilities).HasValue());
        REQUIRE(fixture.owner.ObserveDevice(RightController, XRTrackedDeviceState::Tracked, fixture.capabilities).HasValue());
        const auto retired = fixture.owner.Devices().front();
        const auto tracked = fixture.owner.Devices().back();
        REQUIRE(fixture.owner.Publish(fixture.Request()).HasValue());
        auto old = fixture.Source(LeftController);
        old.pose.time.runtimeSample = Value<XRRuntimeTime>(99);
        std::span<const TrackingSourceEvidence> observations{&old, 1};
        auto time = old.pose.time;
        SECTION("an older packet cannot reconnect a controller") {}
        SECTION("an older empty packet cannot mark a controller lost") {
            observations = {};
        }
        SECTION("a pose outside the packet's cutoff cannot reconnect a controller") {
            time = fixture.Request().time;
        }
        SECTION("a later runtime timestamp cannot reconnect using an older simulation time") {
            old.pose.time = {Value<XRRuntimeTime>(101), Value<XRSimulationTime>(79), {}};
            time = old.pose.time;
        }
        const auto rejected = fixture.owner.ObserveSources(time, observations);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == XRErrors::TimeDomainIncompatible.code.Value());
        CHECK_FALSE(fixture.owner.Current());
        CHECK(fixture.owner.Devices().front() == retired);
        CHECK(fixture.owner.Devices().back() == tracked);

        const std::array current{fixture.Source(LeftController), fixture.Source(RightController)};
        REQUIRE(fixture.owner.ObserveSources(fixture.Request().time, current).HasValue());
        const auto reconnected = fixture.owner.Devices().front();
        CHECK(reconnected.state == XRTrackedDeviceState::Tracked);
        CHECK(reconnected.id.slot.generation == retired.id.slot.generation + 1);
        CHECK(fixture.owner.Devices().back() == tracked);
    }

    TEST_CASE("XRRuntime cannot rewind device evidence after snapshot publication fails", "[xr][tracking-owner]") {
        using enum XRTrackedDeviceRole;
        PublicationFixture fixture;
        REQUIRE(fixture.owner.Publish(fixture.Request()).HasValue());
        auto newer = fixture.Request();
        newer.time = {Value<XRRuntimeTime>(110), Value<XRSimulationTime>(90), {}};
        auto source = fixture.Source(LeftController);
        source.pose.time = newer.time;
        REQUIRE(fixture.owner.ObserveSources(newer.time, {&source, 1}).HasValue());
        const auto tracked = fixture.owner.Devices().front();
        REQUIRE(tracked.state == XRTrackedDeviceState::Tracked);

        SECTION("native action sampling fails before attempting publication") {
            fixture.owner.Revoke();
        }
        SECTION("snapshot validation fails after device admission") {
            auto invalid = newer;
            invalid.origin = Value<XRWorldOriginRevision>(2);
            REQUIRE(fixture.owner.Publish(invalid).HasError());
        }

        const std::array rewind{XRTimeEvidence{Value<XRRuntimeTime>(105), Value<XRSimulationTime>(90), {}},
                                XRTimeEvidence{Value<XRRuntimeTime>(115), Value<XRSimulationTime>(89), {}}};
        for (const auto &time : rewind) {
            auto stale = fixture.Request();
            stale.time = time;
            const auto observation = fixture.owner.ObserveSources(stale.time, {});
            REQUIRE(observation.HasError());
            CHECK(observation.ErrorValue().code.Value() == XRErrors::TimeDomainIncompatible.code.Value());
            CHECK(fixture.owner.Devices().front() == tracked);
            const auto publication = fixture.owner.Publish(stale);
            REQUIRE(publication.HasError());
            CHECK(publication.ErrorValue().code.Value() == XRErrors::TimeDomainIncompatible.code.Value());
            CHECK_FALSE(fixture.owner.Current());
        }

        REQUIRE(fixture.owner.Publish(newer).HasValue());
        REQUIRE(fixture.owner.Current());
        CHECK(fixture.owner.Current()->Sequence() == 2);
        CHECK(fixture.owner.Current()->Devices().front() == tracked);
    }

    TEST_CASE("XRRuntime tracking device reconnect retires old source evidence without replacing the canonical session",
              "[xr][tracking-owner]") {
        PublicationFixture fixture;
        auto device =
            fixture.owner.ObserveDevice(XRTrackedDeviceRole::LeftController, XRTrackedDeviceState::TrackingLost, fixture.capabilities);
        REQUIRE(device.HasValue());
        const auto lost =
            fixture.owner.ObserveDevice(XRTrackedDeviceRole::LeftController, XRTrackedDeviceState::Disconnected, fixture.capabilities);
        REQUIRE(lost.HasValue());
        CHECK(lost.Value() == device.Value());
        const auto connected =
            fixture.owner.ObserveDevice(XRTrackedDeviceRole::LeftController, XRTrackedDeviceState::TrackingLost, fixture.capabilities);
        REQUIRE(connected.HasValue());
        CHECK(connected.Value().slot.generation == device.Value().slot.generation + 1);
        CHECK(connected.Value().session == fixture.session);
        const std::array stale{XRTrackedActionRecord{device.Value(), 0, XRTrackedActionKind::Boolean, true, 1.0F, 0.0F}};
        CHECK(fixture.owner.Publish(fixture.Request(stale)).HasError());
        CHECK(fixture.owner.Current() == nullptr);
    }

    TEST_CASE("XRRuntime never restores a tracking cutoff across a lifecycle interruption", "[xr][tracking-owner]") {
        PublicationFixture fixture;
        REQUIRE(fixture.owner.Publish(fixture.Request()).HasValue());
        REQUIRE(fixture.owner.Current() != nullptr);
        const auto revision = fixture.owner.Current()->Revision();
        bool interrupted = true;
        SECTION("duplicate focus events preserve uninterrupted cutoffs") {
            interrupted = false;
        }
        SECTION("focus loss and return without an intermediate read") {
            REQUIRE(fixture.lifecycle.ApplyEvent(fixture.session, XRSessionEvent::FocusLost).HasValue());
        }
        SECTION("visibility loss drops every previous observation") {
            REQUIRE(fixture.lifecycle.ApplyEvent(fixture.session, XRSessionEvent::VisibilityLost).HasValue());
            REQUIRE(fixture.lifecycle.ApplyEvent(fixture.session, XRSessionEvent::BecameVisible).HasValue());
        }
        SECTION("restarting the retained native session cannot restore its cutoff") {
            REQUIRE(fixture.lifecycle.ApplyEvent(fixture.session, XRSessionEvent::Stopping).HasValue());
            REQUIRE(fixture.lifecycle.ApplyEvent(fixture.session, XRSessionEvent::Idle).HasValue());
            REQUIRE(fixture.lifecycle.ApplyEvent(fixture.session, XRSessionEvent::Ready).HasValue());
            REQUIRE(fixture.lifecycle.ApplyEvent(fixture.session, XRSessionEvent::Started).HasValue());
            REQUIRE(fixture.lifecycle.ApplyEvent(fixture.session, XRSessionEvent::BecameVisible).HasValue());
        }
        REQUIRE(fixture.lifecycle.ApplyEvent(fixture.session, XRSessionEvent::BecameFocused).HasValue());
        CHECK(fixture.lifecycle.Snapshot().session == fixture.session);
        if (!interrupted) {
            REQUIRE(fixture.owner.Current() != nullptr);
            CHECK(fixture.owner.Current()->Revision() == revision);
            return;
        }
        CHECK(fixture.owner.Current() == nullptr);
        REQUIRE(fixture.owner.Publish(fixture.Request()).HasValue());
        REQUIRE(fixture.owner.Current() != nullptr);
        CHECK(fixture.owner.Current()->Revision() > revision);
    }

    TEST_CASE("XRRuntime tracking publication closes on actual focus loss and rejects wrong-thread mutation", "[xr][tracking-owner]") {
        PublicationFixture fixture;
        REQUIRE(fixture.owner.Publish(fixture.Request()).HasValue());
        REQUIRE(fixture.lifecycle.ApplyEvent(fixture.session, XRSessionEvent::FocusLost).HasValue());
        CHECK(fixture.owner.Current() == nullptr);
        CHECK(fixture.owner.Publish(fixture.Request()).HasError());
        auto neutral = fixture.Request();
        neutral.focus = XRTrackingFocusState::Unfocused;
        REQUIRE(fixture.owner.Publish(neutral).HasValue());
        REQUIRE(fixture.owner.Current() != nullptr);
        bool rejected{}, foreignBorrowEmpty{};
        std::thread foreign{[&] {
            rejected =
                fixture.owner.ObserveDevice(XRTrackedDeviceRole::LeftController, XRTrackedDeviceState::TrackingLost, fixture.capabilities)
                    .HasError();
            foreignBorrowEmpty = fixture.owner.Current() == nullptr;
        }};
        foreign.join();
        CHECK(rejected);
        CHECK(foreignBorrowEmpty);
        auto stale = fixture.session;
        ++stale.slot.generation;
        fixture.owner.Close(stale);
        CHECK(fixture.owner.Current() != nullptr);
        fixture.lifecycle.Shutdown();
        CHECK(fixture.owner.Current() == nullptr);
        CHECK(fixture.owner.Devices().empty());
    }

    TEST_CASE("XRRuntime tracking visibility must match the current lifecycle without advancing a rejected cutoff",
              "[xr][tracking-owner]") {
        PublicationFixture fixture;
        const auto device =
            fixture.owner.ObserveDevice(XRTrackedDeviceRole::LeftController, XRTrackedDeviceState::TrackingLost, fixture.capabilities);
        REQUIRE(device.HasValue());
        REQUIRE(fixture.owner.Publish(fixture.Request()).HasValue());
        REQUIRE(fixture.owner.Current() != nullptr);
        const auto revision = fixture.owner.Current()->Revision();
        auto current = fixture.Request();
        SECTION("a focused session remains visible") {
            REQUIRE(fixture.lifecycle.Snapshot().state == XRSessionState::Focused);
        }
        SECTION("focus loss keeps a visible session visible") {
            REQUIRE(fixture.lifecycle.ApplyEvent(fixture.session, XRSessionEvent::FocusLost).HasValue());
            REQUIRE(fixture.lifecycle.Snapshot().state == XRSessionState::Visible);
            current.focus = XRTrackingFocusState::Unfocused;
        }
        SECTION("visibility loss leaves a running session hidden") {
            REQUIRE(fixture.lifecycle.ApplyEvent(fixture.session, XRSessionEvent::VisibilityLost).HasValue());
            REQUIRE(fixture.lifecycle.Snapshot().state == XRSessionState::Running);
            current.focus = XRTrackingFocusState::Unfocused;
            current.visibility = XRTrackingVisibilityState::Hidden;
        }

        auto mismatched = current;
        mismatched.time = {Value<XRRuntimeTime>(200), Value<XRSimulationTime>(160), {}};
        mismatched.visibility = current.visibility == XRTrackingVisibilityState::Visible ? XRTrackingVisibilityState::Hidden
                                                                                         : XRTrackingVisibilityState::Visible;
        const auto rejected = fixture.owner.Publish(mismatched);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == XRErrors::TrackingSnapshotInvalid.code.Value());
        CHECK(fixture.owner.Current() == nullptr);

        REQUIRE(fixture.owner.Publish(current).HasValue());
        const auto *accepted = fixture.owner.Current();
        REQUIRE(accepted != nullptr);
        CHECK(accepted->Visibility() == current.visibility);
        CHECK(accepted->Focus() == current.focus);
        CHECK(accepted->Revision().Value() == revision.Value() + 1);
        CHECK(accepted->SampledAt() == current.time.runtimeSample);
        REQUIRE(accepted->Devices().size() == 1);
        CHECK(accepted->Devices().front().id == device.Value());
    }
}  // namespace Horo::XR::RuntimeInternal
