#include "Horo/XR/XRCapabilities.h"
#include "Horo/XR/XRInteraction.h"
#include "support/AllocationProbe.h"
#include "support/xr/XRHandTestSupport.h"

#include <catch2/generators/catch_generators.hpp>
#include <cmath>
#include <limits>
#include <type_traits>

namespace Horo::XR {
    namespace {
        using namespace SimulatorTests;

        struct HandFixture final {
            XRSessionId session{{Value<XRRuntimeGeneration>(1), {1, 1}}, {1, 1}};
            XRTrackedDeviceRecord device{{session, {0, 1}}, XRTrackedDeviceRole::LeftHand, XRTrackedDeviceState::Tracked, {}};
            std::array<XRHandJointRecord, 1> joints{Joint(session, device.id)};

            HandFixture() {
                device.capabilities.values[static_cast<std::size_t>(XRTrackedDeviceCapability::HandJoints)] = true;
            }

            XRTrackingSnapshotDescriptor Descriptor() const {
                return {.session = session,
                        .revision = Value<XRTrackingSnapshotRevision>(1),
                        .sequence = 1,
                        .sampledAt = Value<XRRuntimeTime>(100),
                        .worldOriginRevision = Origin(),
                        .focus = XRTrackingFocusState::Focused,
                        .visibility = XRTrackingVisibilityState::Visible,
                        .state = XRTrackingState::Active,
                        .limits = {5, 5, 0, XRHandTrackingHardLimits::MaximumJoints},
                        .devices = {&device, 1},
                        .handJoints = joints};
            }
        };

        bool Accepted(const HandFixture &fixture, const XRTrackingSnapshotDescriptor &descriptor) {
            return XRTrackingSnapshot::Create(descriptor, fixture.session, Origin()).HasValue();
        }
    }  // namespace

    TEST_CASE("A tracked palm and its own joints cannot disagree on a live space slot", "[xr][hands][tracking-snapshot]") {
        HandFixture fixture;
        fixture.device.capabilities.values[static_cast<std::size_t>(XRTrackedDeviceCapability::PalmPose)] = true;
        auto pose = Pose(fixture.session);
        bool compatible = false;
        SECTION("shared palm and joint space") {
            compatible = true;
        }
        SECTION("separate slots can use independent generations") {
            pose.source.id.slot = {4, 2};
            compatible = true;
        }
        SECTION("palm retains a replaced joint source") {
            ++pose.source.id.slot.generation;
        }
        SECTION("palm retains a replaced target") {
            ++pose.target.id.slot.generation;
        }
        SECTION("palm source reuses a joint target with different meaning") {
            pose.source.id = pose.target.id;
            pose.target.id.slot.index = 4;
        }
        SECTION("palm target reuses a joint source") {
            pose.target.id = pose.source.id;
            pose.source.id.slot.index = 4;
        }
        const auto sample = XRPoseSample::Create(pose, fixture.session, Origin());
        REQUIRE(sample.HasValue());
        const XRTrackedPoseRecord palm{fixture.device.id, XRTrackedPoseKind::Palm, sample.Value()};
        auto descriptor = fixture.Descriptor();
        descriptor.poses = {&palm, 1};
        const auto result = XRTrackingSnapshot::Create(descriptor, fixture.session, Origin());
        if (compatible)
            CHECK(result.HasValue());
        else
            CHECK(ErrorIs(result, XRErrors::CoordinateSpaceIncompatible));
    }

    TEST_CASE("A tracked palm and the joints of its device share a simulation cutoff", "[xr][hands][tracking-snapshot]") {
        HandFixture fixture;
        fixture.device.capabilities.values[static_cast<std::size_t>(XRTrackedDeviceCapability::PalmPose)] = true;
        auto pose = Pose(fixture.session);
        pose.time.simulation = Value<XRSimulationTime>(0);
        const auto sample = XRPoseSample::Create(pose, fixture.session, Origin());
        REQUIRE(sample.HasValue());
        const XRTrackedPoseRecord palm{fixture.device.id, XRTrackedPoseKind::Palm, sample.Value()};
        auto descriptor = fixture.Descriptor();
        descriptor.poses = {&palm, 1};
        CHECK(ErrorIs(XRTrackingSnapshot::Create(descriptor, fixture.session, Origin()), XRErrors::TimeDomainIncompatible));
        fixture.joints.front().sample = sample.Value();
        CHECK(Accepted(fixture, descriptor));
        descriptor.poses = {};
        CHECK(Accepted(fixture, descriptor));
    }

    TEST_CASE("A single anatomical pose cannot reference two generations of its own space", "[xr][hands][tracking-snapshot]") {
        HandFixture fixture;
        auto pose = Pose(fixture.session);
        pose.source.id.slot = {5, 1};
        pose.target.id.slot = {5, 2};
        const auto sample = XRPoseSample::Create(pose, fixture.session, Origin());
        REQUIRE(sample.HasValue());
        SECTION("standalone joint validation") {
            fixture.joints.front().sample = sample.Value();
            CHECK(ErrorIs(ValidateXRHandJointRecord(fixture.joints.front(), fixture.session, pose.time.runtimeSample, Origin()),
                          XRErrors::CoordinateSpaceIncompatible));
        }
        SECTION("the palm slot is independent of every published joint slot") {
            fixture.device.capabilities.values[static_cast<std::size_t>(XRTrackedDeviceCapability::PalmPose)] = true;
            const XRTrackedPoseRecord palm{fixture.device.id, XRTrackedPoseKind::Palm, sample.Value()};
            auto descriptor = fixture.Descriptor();
            descriptor.poses = {&palm, 1};
            CHECK(ErrorIs(XRTrackingSnapshot::Create(descriptor, fixture.session, Origin()), XRErrors::CoordinateSpaceIncompatible));
            descriptor.handJoints = {};
            CHECK(ErrorIs(XRTrackingSnapshot::Create(descriptor, fixture.session, Origin()), XRErrors::CoordinateSpaceIncompatible));
        }
    }

    TEST_CASE("Canonical XR hands are bounded owned anatomical evidence with allocation free queries", "[xr][hands]") {
        HandFixture fixture;
        const auto descriptor = fixture.Descriptor();
        const auto origin = Origin();
        const auto before = Tests::AllocationProbe::Count();
        const auto snapshot = XRTrackingSnapshot::Create(descriptor, fixture.session, origin);
        const auto after = Tests::AllocationProbe::Count();
        REQUIRE(snapshot.HasValue());
        CHECK(before == after);
        const auto queryBefore = Tests::AllocationProbe::Count();
        const auto joint =
            QueryXRHandJoint(snapshot.Value(), fixture.device.id, XRHandJoint::Palm, fixture.session, descriptor.revision, origin);
        const auto queryAfter = Tests::AllocationProbe::Count();
        REQUIRE(joint.HasValue());
        CHECK(queryBefore == queryAfter);
        REQUIRE(joint.Value().sample.has_value());
        const auto &position = joint.Value().sample->Components().positionMeters.value;
        REQUIRE(position.has_value());
        CHECK(position->x == 1);
        CHECK(joint.Value().radiusMeters == 0.01F);
        fixture.joints[0].radiusMeters = 0.5F;
        CHECK(snapshot.Value().HandJoints()[0].radiusMeters == 0.01F);
        CHECK(XRHandTrackingHardLimits::MaximumJoints == 52);
        INFO("snapshot=" << sizeof(XRTrackingSnapshot) << " joint=" << sizeof(XRHandJointRecord));
        CHECK(sizeof(XRTrackingSnapshot) <= 256U * 1024U);
        CHECK(sizeof(XRHandJointRecord) <= 512U);
    }

    TEST_CASE("Canonical XR hand records reject malformed values and controller aliases", "[xr][hands]") {
        HandFixture fixture;
        SECTION("controller cannot advertise anatomical joints") {
            fixture.device.role = XRTrackedDeviceRole::LeftController;
        }
        SECTION("handedness must match the device") {
            fixture.joints[0].hand = XRHandedness::Right;
        }
        SECTION("unknown anatomy") {
            fixture.joints[0].joint = XRHandJoint::Count;
        }
        SECTION("missing evidence") {
            fixture.joints[0].sample.reset();
        }
        SECTION("nonfinite radius") {
            fixture.joints[0].radiusMeters = std::numeric_limits<float>::quiet_NaN();
        }
        SECTION("negative radius") {
            fixture.joints[0].radiusMeters = -1;
        }
        SECTION("unfocused snapshots cannot retain live hands") {
            auto descriptor = fixture.Descriptor();
            descriptor.focus = XRTrackingFocusState::Unfocused;
            CHECK_FALSE(Accepted(fixture, descriptor));
            return;
        }
        SECTION("stale device generation") {
            ++fixture.joints[0].device.slot.generation;
        }
        SECTION("wrong cutoff") {
            fixture.joints[0] = Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::Palm, 101);
        }
        CHECK_FALSE(Accepted(fixture, fixture.Descriptor()));
    }

    TEST_CASE("Canonical XR hand admission rejects overflow duplicate anatomy and stale queries", "[xr][hands]") {
        HandFixture fixture;
        auto descriptor = fixture.Descriptor();
        descriptor.limits.maximumHandJoints = 0;
        CHECK_FALSE(Accepted(fixture, descriptor));
        descriptor = fixture.Descriptor();
        const std::array duplicates{fixture.joints[0], fixture.joints[0]};
        descriptor.handJoints = duplicates;
        CHECK_FALSE(Accepted(fixture, descriptor));
        descriptor = fixture.Descriptor();
        const auto snapshot = XRTrackingSnapshot::Create(descriptor, fixture.session, Origin()).Value();
        auto stale = fixture.session;
        ++stale.slot.generation;
        CHECK(ErrorIs(QueryXRHandJoint(snapshot, fixture.device.id, XRHandJoint::Palm, stale, descriptor.revision, Origin()),
                      XRErrors::IdentityStale));
        CHECK(ErrorIs(QueryXRHandJoint(snapshot, fixture.device.id, XRHandJoint::Palm, fixture.session, descriptor.revision,
                                       Value<XRWorldOriginRevision>(2)),
                      XRErrors::OriginRevisionStale));
        CHECK(ErrorIs(QueryXRHandJoint(snapshot, fixture.device.id, XRHandJoint::Wrist, fixture.session, descriptor.revision, Origin()),
                      XRErrors::OperationUnavailable));
    }

    TEST_CASE("XR hand publication rejects same-hand joints from different reference or simulation evidence", "[xr][hands]") {
        HandFixture fixture;
        auto descriptor = fixture.Descriptor();
        const auto thumb = Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::ThumbTip);
        auto index = Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::IndexTip);
        const std::array coherent{thumb, index};
        descriptor.handJoints = coherent;
        REQUIRE(Accepted(fixture, descriptor));

        auto candidate = Pose(fixture.session);
        const ErrorCodeDescriptor *expected{};
        SECTION("same origin with a different exact target space") {
            ++candidate.target.id.slot.index;
            expected = &XRErrors::CoordinateSpaceIncompatible;
        }
        SECTION("same runtime timestamp with a different simulation time") {
            candidate.time.simulation = Value<XRSimulationTime>(101);
            expected = &XRErrors::TimeDomainIncompatible;
        }
        const auto pose = XRPoseSample::Create(candidate, fixture.session, Origin());
        REQUIRE(pose.HasValue());
        index.sample = pose.Value();
        const std::array mixed{thumb, index};
        descriptor.handJoints = mixed;
        REQUIRE(expected);
        CHECK(ErrorIs(XRTrackingSnapshot::Create(descriptor, fixture.session, Origin()), *expected));
    }

    TEST_CASE("Canonical XR hand loss publishes empty evidence rather than stale joints", "[xr][hands]") {
        HandFixture fixture;
        fixture.device.state = XRTrackedDeviceState::TrackingLost;
        auto descriptor = fixture.Descriptor();
        descriptor.state = XRTrackingState::TrackingLost;
        CHECK_FALSE(Accepted(fixture, descriptor));
        descriptor.handJoints = {};
        const auto snapshot = XRTrackingSnapshot::Create(descriptor, fixture.session, Origin());
        REQUIRE(snapshot.HasValue());
        CHECK(snapshot.Value().HandJoints().empty());
        CHECK(ErrorIs(QueryXRHandJoint(snapshot.Value(), fixture.device.id, XRHandJoint::Palm, fixture.session, descriptor.revision,
                                       Origin()),
                      XRErrors::OperationUnavailable));
    }

    TEST_CASE("XR gesture policy reads exact immutable joint evidence without allocations", "[xr][hands][gesture]") {
        HandFixture fixture;
        const auto thumb = Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::ThumbTip);
        const auto index = Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::IndexTip);
        auto descriptor = fixture.Descriptor();
        const std::array joints{thumb, index};
        descriptor.handJoints = joints;
        const auto snapshot = XRTrackingSnapshot::Create(descriptor, fixture.session, Origin());
        REQUIRE(snapshot.HasValue());
        XRContactPinchGesturePolicy contact;
        const auto before = Tests::AllocationProbe::Count();
        const auto gestures =
            DeriveXRHandGestures(snapshot.Value(), fixture.session, descriptor.revision, descriptor.worldOriginRevision, contact);
        const auto after = Tests::AllocationProbe::Count();
        REQUIRE(gestures.HasValue());
        CHECK(before == after);
        REQUIRE(gestures.Value().Candidates().size() == 1);
        CHECK(gestures.Value().Candidates().front().confidence == XRTrackingConfidence::High);
        CHECK(snapshot.Value().HandJoints().size() == 2);
        CHECK(DeriveXRHandGestures(snapshot.Value(), fixture.session, Value<XRTrackingSnapshotRevision>(2), Origin(), contact).HasError());

        class SuppressGesture final : public IXRHandGesturePolicy {
        public:
            explicit SuppressGesture(const XRHandJointRecord *published) : published_(published) {}

            mutable bool detached{};

        private:
            std::optional<std::pair<XRHandGestureKind, XRTrackingConfidence>> Classify(
                const std::span<const XRHandJointRecord> input) const noexcept override {
                detached = input.data() != published_ && input.size() == 2;
                return std::nullopt;
            }

            const XRHandJointRecord *published_;
        } suppress{snapshot.Value().HandJoints().data()};

        const auto empty = DeriveXRHandGestures(snapshot.Value(), fixture.session, descriptor.revision, Origin(), suppress);
        REQUIRE(empty.HasValue());
        CHECK(suppress.detached);
        CHECK(empty.Value().Candidates().empty());
        CHECK(snapshot.Value().HandJoints().size() == 2);

        const std::array onlyThumb{thumb};
        descriptor.handJoints = onlyThumb;
        const auto partial = XRTrackingSnapshot::Create(descriptor, fixture.session, Origin());
        REQUIRE(partial.HasValue());
        const auto noTip = DeriveXRHandGestures(partial.Value(), fixture.session, descriptor.revision, Origin(), contact);
        REQUIRE(noTip.HasValue());
        CHECK(noTip.Value().Candidates().empty());
    }

    TEST_CASE("Gesture policies cannot turn a fully lost hand into a candidate", "[xr][hands][gesture]") {
        struct Policy final : IXRHandGesturePolicy {
            mutable std::size_t calls{};
            mutable std::size_t records{};
            bool malformed{};

            std::optional<std::pair<XRHandGestureKind, XRTrackingConfidence>> Classify(
                std::span<const XRHandJointRecord> input) const noexcept override {
                records = input.size();
                ++calls;
                return std::pair{XRHandGestureKind::Pinch, malformed ? XRTrackingConfidence::None : XRTrackingConfidence::High};
            }
        } policy;

        HandFixture fixture;
        auto right = fixture.device;
        ++right.id.slot.index;
        right.role = XRTrackedDeviceRole::RightHand;
        const std::array devices{fixture.device, right};
        std::array joints{fixture.joints.front(), Joint(fixture.session, right.id, XRHandedness::Right, XRHandJoint::Palm),
                          Joint(fixture.session, right.id, XRHandedness::Right, XRHandJoint::IndexTip)};
        const auto lost = XRPoseSample::Create(Pose(fixture.session, 100, false), fixture.session, Origin());
        REQUIRE(lost.HasValue());
        joints.front().sample = lost.Value();
        joints[1].sample = lost.Value();
        SECTION("neither hand supplies a location") {
            joints.back().sample = lost.Value();
        }
        SECTION("the right hand still has one tracked position") {
            auto pose = Pose(fixture.session);
            pose.components.orientation = {};
            pose.components.loss = XRTrackingLossState::OrientationLost;
            joints.back().sample = XRPoseSample::Create(pose, fixture.session, Origin()).Value();
        }
        SECTION("a malformed classification from the tracked hand fails") {
            policy.malformed = true;
        }
        auto descriptor = fixture.Descriptor();
        descriptor.devices = devices;
        descriptor.handJoints = joints;
        const auto snapshot = XRTrackingSnapshot::Create(descriptor, fixture.session, Origin());
        REQUIRE(snapshot.HasValue());
        const auto expected = joints.back().sample->Components().loss == XRTrackingLossState::FullyLost ? 0U : 1U;
        const auto result = DeriveXRHandGestures(snapshot.Value(), fixture.session, descriptor.revision, Origin(), policy);
        CHECK(policy.calls == expected);
        CHECK(policy.records == (expected == 0 ? 0U : 2U));
        if (policy.malformed)
            CHECK(ErrorIs(result, XRErrors::TrackingSnapshotInvalid));
        else {
            REQUIRE(result.HasValue());
            const auto candidates = result.Value().Candidates();
            REQUIRE(candidates.size() == expected);
            if (!candidates.empty())
                CHECK(candidates.front().device == right.id);
        }
    }

    TEST_CASE("XR contact policy rejects mixed hand provenance even for overlapping tips", "[xr][hands][gesture]") {
        HandFixture fixture;
        XRContactPinchGesturePolicy contact;
        const auto thumb = Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::ThumbTip);
        auto index = Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::IndexTip);
        REQUIRE(contact.Classify(std::array{thumb, index}).has_value());

        SECTION("opposite hands") {
            index.hand = XRHandedness::Right;
        }
        SECTION("a replaced device generation") {
            ++index.device.slot.generation;
        }
        SECTION("a different simulation cutoff") {
            index = Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::IndexTip, 101);
        }
        CHECK_FALSE(contact.Classify(std::array{thumb, index}).has_value());
    }

    TEST_CASE("Direct pinch classification requires a canonical hand observation beyond the two tips", "[xr][hands][gesture]") {
        HandFixture fixture;
        auto joints = std::array{Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::ThumbTip),
                                 Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::IndexProximal),
                                 Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::IndexTip)};
        const XRContactPinchGesturePolicy contact;
        REQUIRE(contact.Classify(joints).has_value());
        SECTION("duplicate tip with conflicting radius") {
            joints[1] = joints[0];
            joints[1].radiusMeters.reset();
        }
        SECTION("noncanonical joint order") {
            std::swap(joints[0], joints[1]);
        }
        SECTION("replaced device between the tips") {
            ++joints[1].device.slot.generation;
        }
        SECTION("stale intermediate sample") {
            joints[1] = Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::IndexProximal, 101);
        }
        SECTION("matching devices from a different session than the poses") {
            for (auto &joint : joints)
                ++joint.device.session.slot.generation;
        }
        SECTION("matching render predictions instead of simulation input") {
            auto pose = Pose(fixture.session);
            pose.purpose = XRPosePurpose::PresentationPrediction;
            pose.time.simulation.reset();
            pose.time.renderPrediction = Value<XRRenderPredictionTime>(120);
            for (auto &joint : joints)
                joint.sample = XRPoseSample::Create(pose, fixture.session, Origin()).Value();
        }
        SECTION("invalid hand identity") {
            for (auto &joint : joints)
                joint.hand = XRHandedness::Count;
        }
        CHECK_FALSE(contact.Classify(joints).has_value());
    }

    TEST_CASE("Pinch evidence requires a single live meaning for each hand space slot", "[xr][hands][gesture]") {
        HandFixture fixture;
        auto pose = Pose(fixture.session);
        auto middle = pose;
        middle.source.id.slot.index = 4;
        bool compatible = false;
        SECTION("the thumb source was replaced before the index sample") {
            ++pose.source.id.slot.generation;
        }
        SECTION("the same source slot changes from action to reference space") {
            pose.source.kind = XRSpaceKind::Stage;
        }
        SECTION("the source reuses a retired generation of the target") {
            pose.source.id.slot.index = pose.target.id.slot.index;
            ++pose.source.id.slot.generation;
        }
        SECTION("a separate source slot has an independent generation") {
            pose.source.id.slot.index = 5;
            ++pose.source.id.slot.generation;
            compatible = true;
        }

        const auto thumb = Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::ThumbTip);
        auto knuckle = Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::IndexProximal);
        auto index = Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::IndexTip);
        knuckle.sample = XRPoseSample::Create(middle, fixture.session, Origin()).Value();
        index.sample = XRPoseSample::Create(pose, fixture.session, Origin()).Value();
        const std::array joints{thumb, knuckle, index};
        CHECK(XRContactPinchGesturePolicy{}.Classify(joints).has_value() == compatible);
        auto descriptor = fixture.Descriptor();
        descriptor.handJoints = joints;
        const auto snapshot = XRTrackingSnapshot::Create(descriptor, fixture.session, Origin());
        if (compatible)
            CHECK(snapshot.HasValue());
        else
            CHECK(ErrorIs(snapshot, XRErrors::CoordinateSpaceIncompatible));
    }

    TEST_CASE("XR contact policy preserves pinch geometry across finite coordinate scales", "[xr][hands][gesture]") {
        HandFixture fixture;
        float radius = 1e-25F;
        float separation = 4e-25F;
        bool expected = false;
        SECTION("separated tiny tips do not round into contact") {}
        SECTION("touching large tips remain comparable") {
            radius = 1e25F;
            separation = 2e25F;
            expected = true;
        }
        auto thumb = Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::ThumbTip);
        auto index = Joint(fixture.session, fixture.device.id, XRHandedness::Left, XRHandJoint::IndexTip);
        auto pose = Pose(fixture.session);
        pose.components.positionMeters.value = Math::Vec3{};
        thumb.sample = XRPoseSample::Create(pose, fixture.session, Origin()).Value();
        pose.components.positionMeters.value = Math::Vec3{separation, 0, 0};
        index.sample = XRPoseSample::Create(pose, fixture.session, Origin()).Value();
        thumb.radiusMeters = index.radiusMeters = radius;
        auto descriptor = fixture.Descriptor();
        const std::array joints{thumb, index};
        descriptor.handJoints = joints;
        const auto snapshot = XRTrackingSnapshot::Create(descriptor, fixture.session, Origin());
        REQUIRE(snapshot.HasValue());
        const auto gestures =
            DeriveXRHandGestures(snapshot.Value(), fixture.session, descriptor.revision, Origin(), XRContactPinchGesturePolicy{});
        REQUIRE(gestures.HasValue());
        CHECK(gestures.Value().Candidates().size() == (expected ? 1 : 0));
    }

    TEST_CASE("Legacy native XR snapshots default to no hands and preserve existing enum ordinals", "[xr][hands]") {
        static_assert(static_cast<int>(XRTrackedDeviceRole::GenericTracker) == 3);
        static_assert(static_cast<int>(XRTrackedDeviceCapability::Haptics) == 5);
        static_assert(static_cast<int>(XRCapability::SpaceWarp) == 31);
        CHECK(XRTrackingSnapshotLimits{}.maximumHandJoints == 0);
        CHECK(XRTrackingSnapshotDescriptor{}.handJoints.empty());
        CHECK_FALSE(XRTrackedDeviceCapabilities{}.Has(XRTrackedDeviceCapability::HandJoints));
    }

    TEST_CASE("Interaction geometry is bounded and shares the exact focused world tracking cutoff", "[xr][interaction]") {
        HandFixture fixture;
        auto pose = Pose(fixture.session);
        pose.target.kind = XRSpaceKind::World;
        pose.components.orientation.value = Math::Quaternion::FromAxisAngle({0, 1, 0}, 1.57079632679F);
        const auto joint = XRPoseSample::Create(pose, fixture.session, Origin());
        REQUIRE(joint.HasValue());
        fixture.joints.front().sample = joint.Value();
        auto descriptor = fixture.Descriptor();
        const XRInteractionProbe direct{fixture.device.id, XRHandJoint::Palm, XRInteractionDirectProbe{}, XRTrackingConfidence::High};
        const auto sample = XRTrackingSnapshot::Create(descriptor, fixture.session, Origin());
        REQUIRE(sample.HasValue());
        const auto cutoff = DescribeXRInteractionCutoff(sample.Value());
        const std::array probes{XRInteractionProbe{direct.device, direct.pose, XRInteractionRayProbe{{0, 0, -2}, 4},
                                                   direct.minimumConfidence},
                                direct,
                                XRInteractionProbe{direct.device, direct.pose, XRInteractionProximityProbe{0.25F},
                                                   direct.minimumConfidence}};
        const auto before = Tests::AllocationProbe::Count();
        const auto geometry = BuildXRInteractionCandidates(sample.Value(), cutoff, probes);
        const auto after = Tests::AllocationProbe::Count();
        REQUIRE(geometry.HasValue());
        CHECK(before == after);
        CHECK(geometry.Value().Cutoff() == cutoff);
        const auto candidates = geometry.Value().Candidates();
        REQUIRE(candidates.size() == probes.size());
        const auto &ray = std::get<Math::Ray>(candidates[0].shape);
        CHECK(ray.direction.x < -0.999F);
        CHECK(Math::LengthSquared(ray.direction) >= 0.999F);
        CHECK(ray.maximumDistance == 4.0F);
        auto scaled = probes.front();
        constexpr auto large = std::numeric_limits<float>::max();
        scaled.shape = XRInteractionRayProbe{{large, 0.0F, -large}, 4.0F};
        const auto scaledGeometry = BuildXRInteractionCandidates(sample.Value(), cutoff, std::span{&scaled, 1});
        REQUIRE(scaledGeometry.HasValue());
        const auto scaledRay = std::get<Math::Ray>(scaledGeometry.Value().Candidates().front().shape);
        CHECK(scaledRay.direction.x < -0.7F);
        CHECK(scaledRay.direction.z < -0.7F);
        CHECK(std::abs(Math::LengthSquared(scaledRay.direction) - 1.0F) < 1.0e-5F);
        CHECK(scaledRay.maximumDistance == ray.maximumDistance);
        for (const float magnitude : {1.0F, 1.0e-7F, std::numeric_limits<float>::min(), std::numeric_limits<float>::denorm_min()}) {
            CAPTURE(magnitude);
            scaled.shape = XRInteractionRayProbe{{magnitude, 0.0F, -magnitude}, 4.0F};
            const auto equivalent = BuildXRInteractionCandidates(sample.Value(), cutoff, std::span{&scaled, 1});
            REQUIRE(equivalent.HasValue());
            const auto &equivalentRay = std::get<Math::Ray>(equivalent.Value().Candidates().front().shape);
            CHECK(equivalentRay.origin == scaledRay.origin);
            CHECK(Math::NearlyEqual(equivalentRay.direction, scaledRay.direction));
            CHECK(equivalentRay.minimumDistance == scaledRay.minimumDistance);
            CHECK(equivalentRay.maximumDistance == scaledRay.maximumDistance);
        }
        const auto point = std::get<Math::Vec3>(candidates[1].shape);
        CHECK((point == Math::Vec3{1, 2, 3}));
        const auto sphere = std::get<Math::BoundingSphere>(candidates[2].shape);
        CHECK(sphere.center == point);
        CHECK(sphere.radius == 0.25F);
        for (const auto &candidate : candidates) {
            CHECK(candidate.space == pose.target);
            CHECK(candidate.device == fixture.device.id);
        }

        std::array<XRInteractionProbe, XRInteractionCandidates::MaximumProbes + 1> full;
        full.fill(direct);
        CHECK(BuildXRInteractionCandidates(sample.Value(), cutoff, std::span{full}.first(full.size() - 1)).HasValue());
        CHECK(ErrorIs(BuildXRInteractionCandidates(sample.Value(), cutoff, full), XRErrors::CapacityExceeded));

        auto wrongDevice = direct;
        ++wrongDevice.device.slot.generation;
        CHECK(ErrorIs(BuildXRInteractionCandidates(sample.Value(), cutoff, std::array{direct, wrongDevice}), XRErrors::IdentityStale));
        auto wrongKind = direct;
        wrongKind.pose = XRControllerInteractionPose::Aim;
        CHECK(ErrorIs(BuildXRInteractionCandidates(sample.Value(), cutoff, std::array{direct, wrongKind}), XRErrors::OperationUnsupported));
        auto malformed = direct;
        malformed.shape = XRInteractionRayProbe{{0, 0, 0}, 4};
        CHECK(ErrorIs(BuildXRInteractionCandidates(sample.Value(), cutoff, std::array{direct, malformed}), XRErrors::OperationInvalid));
        malformed.shape = XRInteractionRayProbe{{std::numeric_limits<float>::quiet_NaN(), 0, -1}, 4};
        CHECK(ErrorIs(BuildXRInteractionCandidates(sample.Value(), cutoff, std::array{direct, malformed}), XRErrors::OperationInvalid));
        malformed.shape = XRInteractionProximityProbe{std::numeric_limits<float>::infinity()};
        CHECK(ErrorIs(BuildXRInteractionCandidates(sample.Value(), cutoff, std::array{direct, malformed}), XRErrors::OperationInvalid));
        auto stale = cutoff;
        stale.origin = Value<XRWorldOriginRevision>(2);
        CHECK(ErrorIs(BuildXRInteractionCandidates(sample.Value(), stale, probes), XRErrors::OriginRevisionStale));
        stale = cutoff;
        stale.sampledAt = Value<XRRuntimeTime>(101);
        CHECK(ErrorIs(BuildXRInteractionCandidates(sample.Value(), stale, probes), XRErrors::TrackingSnapshotStale));
    }

    TEST_CASE("Interaction bounds must stay finite after placement in World space", "[xr][interaction]") {
        HandFixture fixture;
        auto pose = Pose(fixture.session);
        pose.target.kind = XRSpaceKind::World;
        constexpr float limit = std::numeric_limits<float>::max();
        const float sign = GENERATE(-1.0F, 1.0F);
        pose.components.positionMeters.value = Math::Vec3{sign * (limit / 2), 0, 0};
        fixture.joints.front().sample = XRPoseSample::Create(pose, fixture.session, Origin()).Value();
        const auto snapshot = XRTrackingSnapshot::Create(fixture.Descriptor(), fixture.session, Origin());
        REQUIRE(snapshot.HasValue());
        const auto cutoff = DescribeXRInteractionCutoff(snapshot.Value());
        const XRInteractionProbe direct{fixture.device.id, XRHandJoint::Palm, XRInteractionDirectProbe{}, XRTrackingConfidence::High};
        std::array probes{direct, direct};
        SECTION("a ray can span the full range only when directed inward") {
            probes.back().shape = XRInteractionRayProbe{{-sign, 0, 0}, limit};
            REQUIRE(BuildXRInteractionCandidates(snapshot.Value(), cutoff, probes).HasValue());
            probes.back().shape = XRInteractionRayProbe{{sign, 0, 0}, limit};
        }
        SECTION("a sphere must fit on both sides of the center") {
            probes.back().shape = XRInteractionProximityProbe{limit / 2};
            REQUIRE(BuildXRInteractionCandidates(snapshot.Value(), cutoff, probes).HasValue());
            probes.back().shape = XRInteractionProximityProbe{limit};
        }
        CHECK(ErrorIs(BuildXRInteractionCandidates(snapshot.Value(), cutoff, probes), XRErrors::OperationInvalid));
    }

    TEST_CASE("A single hand joint cannot publish a retired generation of its World slot as its source", "[xr][interaction]") {
        HandFixture fixture;
        auto pose = Pose(fixture.session);
        pose.target.kind = XRSpaceKind::World;
        pose.target.id.slot = {pose.source.id.slot.index, pose.source.id.slot.generation + 1};
        fixture.joints.front().sample = XRPoseSample::Create(pose, fixture.session, Origin()).Value();
        const auto snapshot = XRTrackingSnapshot::Create(fixture.Descriptor(), fixture.session, Origin());
        CHECK(ErrorIs(snapshot, XRErrors::CoordinateSpaceIncompatible));
    }

    TEST_CASE("One interaction batch requires a common World space and simulation time across hands", "[xr][interaction]") {
        HandFixture fixture;
        auto right = fixture.device;
        ++right.id.slot.index;
        right.role = XRTrackedDeviceRole::RightHand;
        const std::array devices{fixture.device, right};
        std::array joints{fixture.joints.front(), Joint(fixture.session, right.id, XRHandedness::Right, XRHandJoint::IndexTip)};
        auto pose = Pose(fixture.session);
        pose.target.kind = XRSpaceKind::World;
        joints.front().sample = XRPoseSample::Create(pose, fixture.session, Origin()).Value();
        const ErrorCodeDescriptor *expected{};
        SECTION("both hands share the same cutoff") {}
        SECTION("distinct source slots can have independent generations") {
            pose.source.id.slot = {4, 2};
        }
        SECTION("one source slot cannot represent two hand space generations") {
            ++pose.source.id.slot.generation;
            expected = &XRErrors::CoordinateSpaceIncompatible;
        }
        SECTION("one source slot cannot represent both an action and a reference space") {
            pose.source.kind = XRSpaceKind::Local;
            expected = &XRErrors::CoordinateSpaceIncompatible;
        }
        SECTION("separate World spaces") {
            ++pose.target.id.slot.index;
            expected = &XRErrors::CoordinateSpaceIncompatible;
        }
        SECTION("same runtime sample at different simulation cutoffs") {
            pose.time.simulation = Value<XRSimulationTime>(101);
            expected = &XRErrors::TimeDomainIncompatible;
        }
        joints.back().sample = XRPoseSample::Create(pose, fixture.session, Origin()).Value();
        auto descriptor = fixture.Descriptor();
        descriptor.devices = devices;
        descriptor.handJoints = joints;
        const auto snapshot = XRTrackingSnapshot::Create(descriptor, fixture.session, Origin());
        REQUIRE(snapshot.HasValue());
        const auto cutoff = DescribeXRInteractionCutoff(snapshot.Value());
        const std::array probes{XRInteractionProbe{fixture.device.id, XRHandJoint::Palm, XRInteractionDirectProbe{},
                                                   XRTrackingConfidence::High},
                                XRInteractionProbe{right.id, XRHandJoint::IndexTip, XRInteractionProximityProbe{0.25F},
                                                   XRTrackingConfidence::High}};
        CHECK(BuildXRInteractionCandidates(snapshot.Value(), cutoff, std::span{probes}.first(1)).HasValue());
        CHECK(BuildXRInteractionCandidates(snapshot.Value(), cutoff, std::span{probes}.last(1)).HasValue());
        const auto batch = BuildXRInteractionCandidates(snapshot.Value(), cutoff, probes);
        if (expected)
            CHECK(ErrorIs(batch, *expected));
        else {
            REQUIRE(batch.HasValue());
            CHECK(batch.Value().Candidates().size() == probes.size());
        }
    }
}  // namespace Horo::XR
