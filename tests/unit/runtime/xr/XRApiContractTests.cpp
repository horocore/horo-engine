#include "Horo/XR/XRCapabilities.h"
#include "Horo/XR/XRErrors.h"
#include "Horo/XR/XRPlaneTracking.h"
#include "Horo/XR/XRSpatialHitTest.h"
#include "support/TypedIdentityTestSupport.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <set>
#include <string_view>
#include <type_traits>

namespace Horo::XR {
    namespace {
        using Horo::Tests::RequireFailureIdentity;

        template <typename Generation> Generation MakeGeneration(const std::uint64_t value) {
            const auto result = Generation::Create(value);
            REQUIRE(result.HasValue());
            return result.Value();
        }

        XRSystemId MakeSystem(const std::uint64_t runtime = 1, const std::uint32_t index = 2, const std::uint32_t generation = 3) {
            return {MakeGeneration<XRRuntimeGeneration>(runtime), {index, generation}};
        }

        XRSessionId MakeSession(const XRSystemId &system, const std::uint32_t index = 4, const std::uint32_t generation = 5) {
            return {system, {index, generation}};
        }

        XRCapabilityDescriptor MakeDescriptor(const XRCapabilityState initial = XRCapabilityState::Unsupported) {
            XRCapabilityDescriptor descriptor{
                .system = MakeSystem(),
                .revision = MakeGeneration<XRCapabilityRevision>(7),
                .limits = {.maximumViews = 4, .maximumSpaces = 32, .maximumActions = 64, .maximumDevices = 8},
            };
            descriptor.states.fill(initial);
            return descriptor;
        }

        XRCapabilitySnapshot MakeSnapshot(const XRCapabilityState initial = XRCapabilityState::Unsupported) {
            const auto result = XRCapabilitySnapshot::Create(MakeDescriptor(initial));
            REQUIRE(result.HasValue());
            return result.Value();
        }

        template <typename Identity> void VerifySessionObjectIdentity(const XRSessionId &activeSession) {
            const Identity identity{activeSession, {9, 10}};
            REQUIRE(identity.IsValid());
            REQUIRE(ValidateXRSessionObject(identity, activeSession).HasValue());
            RequireFailureIdentity(ValidateXRSessionObject(Identity{}, activeSession), XRErrors::IdentityInvalid);
            RequireFailureIdentity(ValidateXRSessionObject(identity, {}), XRErrors::IdentityInvalid);
            RequireFailureIdentity(ValidateXRSessionObject(identity, MakeSession(activeSession.system, 4, 6)), XRErrors::IdentityStale);
        }

        TEST_CASE("XR contract versions reject malformed and incompatible producers", "[unit][xr][contract]") {
            REQUIRE(CurrentXRContractVersion == XRContractVersion{1, 2, 0});
            REQUIRE(RequireXRContractVersion(CurrentXRContractVersion, CurrentXRContractVersion).HasValue());
            RequireFailureIdentity(RequireXRContractVersion(CurrentXRContractVersion, {1, 1, 0}), XRErrors::ContractVersionIncompatible);
            RequireFailureIdentity(RequireXRContractVersion(CurrentXRContractVersion, {1, 0, 0}), XRErrors::ContractVersionIncompatible);
            REQUIRE(RequireXRContractVersion({1, 2, 9}, {1, 3, 0}).HasValue());
            REQUIRE(RequireXRContractVersion({1, 2, 9}, {1, 2, 0}).HasValue());
            RequireFailureIdentity(RequireXRContractVersion({}, CurrentXRContractVersion), XRErrors::ContractVersionInvalid);
            RequireFailureIdentity(RequireXRContractVersion(CurrentXRContractVersion, {}), XRErrors::ContractVersionInvalid);
            RequireFailureIdentity(RequireXRContractVersion({1, 0, 0}, {2, 0, 0}), XRErrors::ContractVersionIncompatible);
            RequireFailureIdentity(RequireXRContractVersion({1, 2, 0}, {1, 1, 99}), XRErrors::ContractVersionIncompatible);
        }

        TEST_CASE("XR identities preserve exact owner generations and reject replacement", "[unit][xr][identity]") {
            REQUIRE(XRRuntimeGeneration::Create(0).HasError());
            REQUIRE(XRCapabilityRevision::Create(0).HasError());
            REQUIRE(MakeGeneration<XRRuntimeGeneration>(9).Value() == 9);
            static_assert(!std::is_same_v<XRRuntimeGeneration, XRCapabilityRevision>);
            static_assert(!std::is_same_v<XRSpaceId, XRViewId>);
            static_assert(!std::is_same_v<XRActionId, XRDeviceId>);
            static_assert(std::is_trivially_copyable_v<XRSystemId>);
            static_assert(std::is_trivially_copyable_v<XRSessionId>);

            const auto system = MakeSystem();
            REQUIRE(system.IsValid());
            REQUIRE(ValidateXRSystem(system, system).HasValue());
            RequireFailureIdentity(ValidateXRSystem({}, system), XRErrors::IdentityInvalid);
            RequireFailureIdentity(ValidateXRSystem(system, {}), XRErrors::IdentityInvalid);
            RequireFailureIdentity(ValidateXRSystem(system, MakeSystem(2)), XRErrors::IdentityStale);
            RequireFailureIdentity(ValidateXRSystem(system, MakeSystem(1, 2, 4)), XRErrors::IdentityStale);

            const auto session = MakeSession(system);
            REQUIRE(session.IsValid());
            REQUIRE(ValidateXRSession(session, session).HasValue());
            RequireFailureIdentity(ValidateXRSession({}, session), XRErrors::IdentityInvalid);
            RequireFailureIdentity(ValidateXRSession(session, {}), XRErrors::IdentityInvalid);
            RequireFailureIdentity(ValidateXRSession(session, MakeSession(system, 4, 6)), XRErrors::IdentityStale);

            VerifySessionObjectIdentity<XRSpaceId>(session);
            VerifySessionObjectIdentity<XRViewId>(session);
            VerifySessionObjectIdentity<XRActionId>(session);
            VerifySessionObjectIdentity<XRDeviceId>(session);
        }

        TEST_CASE("XR identity representations reject every malformed slot component", "[unit][xr][identity]") {
            const auto system = MakeSystem();
            const auto session = MakeSession(system);
            REQUIRE_FALSE(XRSystemId{system.runtime, {Horo::Handle<XRSystemSlotTag>::InvalidIndex, 1}}.IsValid());
            REQUIRE_FALSE(XRSystemId{system.runtime, {1, 0}}.IsValid());
            REQUIRE_FALSE(XRSessionId{system, {Horo::Handle<XRSessionSlotTag>::InvalidIndex, 1}}.IsValid());
            REQUIRE_FALSE(XRSessionId{system, {1, 0}}.IsValid());
            REQUIRE_FALSE(XRViewId{session, {Horo::Handle<XRViewSlotTag>::InvalidIndex, 1}}.IsValid());
            REQUIRE_FALSE(XRViewId{session, {1, 0}}.IsValid());
        }

        TEST_CASE("XR plane snapshot enforces cadence age and exact World scope", "[unit][xr][planes]") {
            const auto session = MakeSession(MakeSystem());
            const XRPlaneScope scope{session,
                                     {{session, {2, 1}}, XRSpaceKind::World, MakeGeneration<XRWorldOriginRevision>(1)},
                                     MakeGeneration<XRPlaneGrant>(1)};
            const auto sampledAt = XRRuntimeTime::Create(100).Value();
            const auto beforeDue = XRRuntimeTime::Create(109).Value();
            const auto due = XRRuntimeTime::Create(110).Value();
            const auto lastFresh = XRRuntimeTime::Create(130).Value();
            const auto stale = XRRuntimeTime::Create(131).Value();
            XRPlanePublication publication;
            RequireFailureIdentity(publication.IsDue(scope, sampledAt), XRErrors::OperationUnavailable);
            REQUIRE(publication.Activate(scope, {2, Duration::FromNanoseconds(10), Duration::FromNanoseconds(30)}).HasValue());
            REQUIRE(publication.IsDue(scope, sampledAt).Value());

            XRPlaneObservation plane{.id = {session, {1, 1}},
                                     .centerMeters = {1.0F, 2.0F, 3.0F},
                                     .extentMeters = {2.0F, 3.0F},
                                     .classification = XRPlaneClassification::Floor,
                                     .confidence = XRTrackingConfidence::High};
            REQUIRE(publication.Publish(scope, sampledAt, std::span{&plane, 1}).HasValue());
            plane.centerMeters = {};

            REQUIRE_FALSE(publication.IsDue(scope, beforeDue).Value());
            REQUIRE(publication.IsDue(scope, due).Value());
            RequireFailureIdentity(publication.Publish(scope, beforeDue, {}), XRErrors::OperationUnavailable);
            RequireFailureIdentity(publication.Read(scope, XRRuntimeTime::Create(99).Value()), XRErrors::TimeDomainIncompatible);
            RequireFailureIdentity(publication.Read(scope, stale), XRErrors::TrackingSnapshotStale);
            auto recentered = scope;
            recentered.space.worldOriginRevision = MakeGeneration<XRWorldOriginRevision>(2);
            RequireFailureIdentity(publication.Read(recentered, lastFresh), XRErrors::IdentityStale);

            const auto snapshot = publication.Read(scope, lastFresh);
            REQUIRE(snapshot.HasValue());
            REQUIRE(snapshot.Value().Scope() == scope);
            REQUIRE(snapshot.Value().SampledAt() == sampledAt);
            REQUIRE(snapshot.Value().Planes().size() == 1);
            const auto center = snapshot.Value().Planes().front().centerMeters;
            REQUIRE(center.x == 1.0F);
            REQUIRE(center.y == 2.0F);
            REQUIRE(center.z == 3.0F);
            REQUIRE(snapshot.Value().Planes().front().classification == XRPlaneClassification::Floor);
            REQUIRE(publication.Publish(scope, stale, {}).HasValue());
            REQUIRE(publication.Read(scope, stale).Value().Planes().empty());
        }

        TEST_CASE("XR plane publication rejects entire invalid batches and revoked grants", "[unit][xr][planes]") {
            const auto session = MakeSession(MakeSystem());
            const XRPlaneScope scope{session,
                                     {{session, {2, 1}}, XRSpaceKind::World, MakeGeneration<XRWorldOriginRevision>(1)},
                                     MakeGeneration<XRPlaneGrant>(7)};
            const XRPlaneLimits limits{2, Duration::FromNanoseconds(10), Duration::FromNanoseconds(30)};
            const auto first = XRRuntimeTime::Create(200).Value();
            const auto next = XRRuntimeTime::Create(210).Value();
            auto invalidScope = scope;
            invalidScope.space.kind = XRSpaceKind::Local;
            XRPlanePublication publication;
            RequireFailureIdentity(publication.Activate(invalidScope, limits), XRErrors::OperationInvalid);
            auto excessiveLimits = limits;
            excessiveLimits.maximumPlanes = XRPlaneSnapshot::MaximumPlanes + 1;
            RequireFailureIdentity(publication.Activate(scope, excessiveLimits), XRErrors::CapacityExceeded);
            REQUIRE(publication.Activate(scope, limits).HasValue());
            RequireFailureIdentity(publication.Activate(scope, limits), XRErrors::OperationIncompatible);

            const XRPlaneObservation plane{.id = {session, {1, 1}}, .extentMeters = {1.0F, 1.0F}, .confidence = XRTrackingConfidence::Low};
            REQUIRE(publication.Publish(scope, first, std::span{&plane, 1}).HasValue());
            std::array batch{plane, plane, plane};
            RequireFailureIdentity(publication.Publish(scope, next, batch), XRErrors::CapacityExceeded);
            RequireFailureIdentity(publication.Publish(scope, next, std::span{batch}.first(2)), XRErrors::TrackingSnapshotInvalid);
            batch[1].id = {session, {1, 2}};
            RequireFailureIdentity(publication.Publish(scope, next, std::span{batch}.first(2)), XRErrors::TrackingSnapshotInvalid);
            batch[1].id = {session, {2, 1}};
            batch[1].extentMeters.x = -1.0F;
            RequireFailureIdentity(publication.Publish(scope, next, std::span{batch}.first(2)), XRErrors::TrackingSnapshotInvalid);
            REQUIRE(publication.Read(scope, next).Value().SampledAt() == first);
            batch[1].extentMeters.x = 1.0F;
            REQUIRE(publication.Publish(scope, next, std::span{batch}.first(2)).HasValue());
            REQUIRE(publication.Read(scope, next).Value().Planes().size() == 2);
            const auto replacementTime = XRRuntimeTime::Create(220).Value();
            batch[0].id = {session, {1, 2}};
            REQUIRE(publication.Publish(scope, replacementTime, std::span{batch}.first(2)).HasValue());
            const auto replacementSnapshot = publication.Read(scope, replacementTime).Value();
            CHECK(replacementSnapshot.Planes().front().id == batch[0].id);
            const auto replayTime = XRRuntimeTime::Create(230).Value();
            batch[0].id = plane.id;
            RequireFailureIdentity(publication.Publish(scope, replayTime, std::span{batch}.first(2)), XRErrors::IdentityStale);
            CHECK(replacementSnapshot.IsRetained());
            const auto stillCurrent = publication.Read(scope, replayTime).Value();
            CHECK(stillCurrent.SampledAt() == replacementTime);
            CHECK(stillCurrent.Planes().front().id == replacementSnapshot.Planes().front().id);

            publication.Revoke();
            RequireFailureIdentity(publication.Read(scope, next), XRErrors::OperationUnavailable);
            RequireFailureIdentity(publication.Publish(scope, next, {}), XRErrors::OperationUnavailable);
            RequireFailureIdentity(publication.Activate(scope, limits), XRErrors::IdentityStale);
            auto replacement = scope;
            replacement.session = MakeSession(session.system, 4, 6);
            replacement.space.id.session = replacement.session;
            replacement.grant = MakeGeneration<XRPlaneGrant>(8);
            REQUIRE(publication.Activate(replacement, limits).HasValue());
            RequireFailureIdentity(publication.Read(scope, next), XRErrors::IdentityStale);
            RequireFailureIdentity(publication.Read(replacement, next), XRErrors::OperationUnavailable);
            publication.Revoke();
        }

        TEST_CASE("XR environment queries preserve finite plane bounds and deterministic source provenance", "[unit][xr][spatial]") {
            const auto session = MakeSession(MakeSystem());
            const XRPlaneScope scope{session,
                                     {{session, {2, 1}}, XRSpaceKind::World, MakeGeneration<XRWorldOriginRevision>(4)},
                                     MakeGeneration<XRPlaneGrant>(2)};
            const auto sampledAt = XRRuntimeTime::Create(100).Value();
            XRPlanePublication publication;
            const XRPlaneLimits limits{4, Duration::FromNanoseconds(10), Duration::FromNanoseconds(30)};
            REQUIRE(publication.Activate(scope, limits).HasValue());
            const std::array planes{XRPlaneObservation{.id = {session, {1, 1}},
                                                       .extentMeters = {2.0F, 2.0F},
                                                       .classification = XRPlaneClassification::Floor,
                                                       .confidence = XRTrackingConfidence::High},
                                    XRPlaneObservation{.id = {session, {2, 1}},
                                                       .centerMeters = {0.0F, 1.0F, 0.0F},
                                                       .extentMeters = {2.0F, 2.0F},
                                                       .classification = XRPlaneClassification::Platform,
                                                       .confidence = XRTrackingConfidence::Low},
                                    XRPlaneObservation{.id = {session, {3, 1}},
                                                       .centerMeters = {0.0F, 1.0F, 0.0F},
                                                       .extentMeters = {3.0F, 3.0F},
                                                       .confidence = XRTrackingConfidence::High}};
            REQUIRE(publication.Publish(scope, sampledAt, planes).HasValue());
            const auto snapshot = publication.Read(scope, sampledAt);
            REQUIRE(snapshot.HasValue());
            XRSpatialHitRequest request{scope,
                                        {{1.0F, 2.0F, 0.0F}, {0.0F, -2.0F, 0.0F}, 0.0F, 2.0F},
                                        XRRuntimeTime::Create(130).Value(),
                                        Duration::FromNanoseconds(30),
                                        3};
            const auto found = QueryXRPlaneHits(snapshot.Value(), request);
            REQUIRE(found.HasValue());
            REQUIRE(found.Value().Hits().size() == 3);
            CHECK(found.Value().Source() == scope);
            CHECK(found.Value().SampledAt() == sampledAt);
            CHECK(found.Value().Hits()[0].plane == planes[1].id);
            CHECK(found.Value().Hits()[0].confidence == XRTrackingConfidence::Low);
            CHECK(found.Value().Hits()[1].plane == planes[2].id);
            CHECK(found.Value().Hits()[2].plane == planes[0].id);
            CHECK(found.Value().Hits()[2].intersection.distance == 2.0F);

            SECTION("the normalized World segment must have a finite endpoint even on a miss") {
                constexpr float limit = std::numeric_limits<float>::max();
                auto distant = request;
                distant.ray = {{limit / 2, 2, 0}, {2, 0, 0}, 0, limit};
                RequireFailureIdentity(QueryXRPlaneHits(snapshot.Value(), distant), XRErrors::OperationInvalid);
                distant.ray.direction.x = -2;
                const auto inward = QueryXRPlaneHits(snapshot.Value(), distant);
                REQUIRE(inward.HasValue());
                CHECK(inward.Value().Hits().empty());
            }

            request.expectedSampledAt = sampledAt;
            REQUIRE(QueryXRPlaneHits(snapshot.Value(), request).HasValue());
            const auto later = XRRuntimeTime::Create(110).Value();
            REQUIRE(publication.Publish(scope, later, planes).HasValue());
            const auto replacement = publication.Read(scope, later);
            REQUIRE(replacement.HasValue());
            RequireFailureIdentity(QueryXRPlaneHits(replacement.Value(), request), XRErrors::TrackingSnapshotStale);
            request.expectedSampledAt.reset();

            request.ray.origin.x = 1.51F;
            const auto miss = QueryXRPlaneHits(snapshot.Value(), request);
            REQUIRE(miss.HasValue());
            CHECK(miss.Value().Hits().empty());
            request.ray.origin.x = 1.0F;
            request.maximumHits = 2;
            RequireFailureIdentity(QueryXRPlaneHits(snapshot.Value(), request), XRErrors::CapacityExceeded);
            request.maximumHits = 3;
            request.ray.direction = {};
            RequireFailureIdentity(QueryXRPlaneHits(snapshot.Value(), request), XRErrors::OperationInvalid);
            request.now = XRRuntimeTime::Create(131).Value();
            RequireFailureIdentity(QueryXRPlaneHits(snapshot.Value(), request), XRErrors::TrackingSnapshotStale);
            request.scope.space.worldOriginRevision = MakeGeneration<XRWorldOriginRevision>(5);
            RequireFailureIdentity(QueryXRPlaneHits(snapshot.Value(), request), XRErrors::IdentityStale);
            publication.Revoke();
            RequireFailureIdentity(publication.Read(scope, sampledAt), XRErrors::OperationUnavailable);
        }

        TEST_CASE("XR plane hit testing stays finite at a distant world origin", "[unit][xr][spatial]") {
            const auto session = MakeSession(MakeSystem());
            const XRPlaneScope scope{session,
                                     {{session, {2, 1}}, XRSpaceKind::World, MakeGeneration<XRWorldOriginRevision>(1)},
                                     MakeGeneration<XRPlaneGrant>(1)};
            const auto sampleTime = XRRuntimeTime::Create(100).Value();
            const Math::Vec3 center{3e38F, 3e38F, 0.0F};
            const XRPlaneObservation plane{.id = {session, {1, 1}},
                                           .centerMeters = center,
                                           .orientation = Math::Quaternion::FromAxisAngle({0, 0, 1}, -0.7853981634F),
                                           .extentMeters = {2, 2},
                                           .confidence = XRTrackingConfidence::High};
            XRPlanePublication publication;
            REQUIRE(publication.Activate(scope, {1, Duration::FromNanoseconds(10), Duration::FromNanoseconds(30)}).HasValue());
            REQUIRE(publication.Publish(scope, sampleTime, std::span{&plane, 1}).HasValue());
            const auto snapshot = publication.Read(scope, sampleTime);
            REQUIRE(snapshot.HasValue());
            const XRSpatialHitRequest request{scope, {center, {0, -1, 0}, 0, 1}, sampleTime, Duration::FromNanoseconds(30), 1};
            const auto hits = QueryXRPlaneHits(snapshot.Value(), request);
            REQUIRE(hits.HasValue());
            REQUIRE(hits.Value().Hits().size() == 1);
            CHECK(hits.Value().Hits().front().intersection.position == center);
            CHECK(hits.Value().Hits().front().intersection.distance == 0.0F);
        }

        TEST_CASE("XR placement points remain on the observed surface when ray distance rounds", "[unit][xr][spatial]") {
            const auto session = MakeSession(MakeSystem());
            const XRPlaneScope scope{session,
                                     {{session, {2, 1}}, XRSpaceKind::World, MakeGeneration<XRWorldOriginRevision>(1)},
                                     MakeGeneration<XRPlaneGrant>(1)};
            const auto now = XRRuntimeTime::Create(100).Value();
            const XRPlaneObservation plane{.id = {session, {1, 1}},
                                           .centerMeters = {1, 0.01F, 2},
                                           .extentMeters = {2, 2},
                                           .confidence = XRTrackingConfidence::High};
            XRPlanePublication publication;
            REQUIRE(publication.Activate(scope, {1, Duration::FromNanoseconds(10), Duration::FromNanoseconds(30)}).HasValue());
            REQUIRE(publication.Publish(scope, now, std::span{&plane, 1}).HasValue());
            const auto snapshot = publication.Read(scope, now);
            REQUIRE(snapshot.HasValue());
            const XRSpatialHitRequest request{scope, {{1.5F, 1000, 1.5F}, {0, -1, 0}, 0, 1000}, now, Duration::FromNanoseconds(30), 1};
            const auto hits = QueryXRPlaneHits(snapshot.Value(), request);
            REQUIRE(hits.HasValue());
            REQUIRE(hits.Value().Hits().size() == 1);
            const auto &hit = hits.Value().Hits().front().intersection;
            CHECK(hit.position == Math::Vec3{1.5F, plane.centerMeters.y, 1.5F});
            CHECK(hit.distance == 999.99F);
        }

        TEST_CASE("XR placement ranks the nearer surface before rounding distances for publication", "[unit][xr][spatial]") {
            const auto session = MakeSession(MakeSystem());
            const XRPlaneScope scope{session,
                                     {{session, {2, 1}}, XRSpaceKind::World, MakeGeneration<XRWorldOriginRevision>(1)},
                                     MakeGeneration<XRPlaneGrant>(1)};
            const auto now = XRRuntimeTime::Create(100).Value();
            const auto age = Duration::FromNanoseconds(30);
            const auto surface = [&](std::uint32_t slot, float height) {
                return XRPlaneObservation{.id = {session, {slot, 1}},
                                          .centerMeters = {0, height, 0},
                                          .extentMeters = {2, 2},
                                          .confidence = XRTrackingConfidence::High};
            };
            const std::array planes{surface(1, 0.0F), surface(2, 0.01F), surface(3, 0.01F)};
            XRPlanePublication publication;
            REQUIRE(publication.Activate(scope, {3, Duration::FromNanoseconds(10), age}).HasValue());
            REQUIRE(publication.Publish(scope, now, planes).HasValue());
            const auto snapshot = publication.Read(scope, now);
            REQUIRE(snapshot.HasValue());
            const XRSpatialHitRequest request{scope, {{0, 1'000'000, 0}, {0, -1, 0}, 0, 1'000'000}, now, age, 3};
            const auto result = QueryXRPlaneHits(snapshot.Value(), request);
            REQUIRE(result.HasValue());
            const auto hits = result.Value().Hits();
            REQUIRE(hits.size() == planes.size());
            CHECK(hits.front().intersection.distance == hits.back().intersection.distance);
            CHECK(hits.front().intersection.position.y == planes[1].centerMeters.y);
            CHECK(hits[0].plane == planes[1].id);
            CHECK(hits[1].plane == planes[2].id);
            CHECK(hits[2].plane == planes[0].id);
        }

        TEST_CASE("Retained XR plane copies cannot outlive their observation policy or grant", "[unit][xr][planes][spatial]") {
            const auto session = MakeSession(MakeSystem());
            const XRPlaneScope scope{session,
                                     {{session, {2, 1}}, XRSpaceKind::World, MakeGeneration<XRWorldOriginRevision>(1)},
                                     MakeGeneration<XRPlaneGrant>(1)};
            const XRPlaneLimits limits{2, Duration::FromNanoseconds(10), Duration::FromNanoseconds(30)};
            const auto sampledAt = XRRuntimeTime::Create(100).Value();
            std::optional<XRPlanePublication> publication{std::in_place};
            REQUIRE(publication->Activate(scope, limits).HasValue());
            const XRPlaneObservation plane{.id = {session, {1, 1}}, .extentMeters = {2, 2}, .confidence = XRTrackingConfidence::High};
            REQUIRE(publication->Publish(scope, sampledAt, std::span{&plane, 1}).HasValue());
            const auto snapshot = publication->Read(scope, sampledAt);
            REQUIRE(snapshot.HasValue());
            CHECK_FALSE(snapshot.Value().RetainsObservation(XRRuntimeTime::Create(99).Value()));
            CHECK(snapshot.Value().RetainsObservation(sampledAt));
            XRSpatialHitRequest request{scope,
                                        {{0, 1, 0}, {0, -1, 0}, 0, 2},
                                        XRRuntimeTime::Create(130).Value(),
                                        Duration::FromNanoseconds(60),
                                        1};
            const auto hits = QueryXRPlaneHits(snapshot.Value(), request);
            REQUIRE(hits.HasValue());
            REQUIRE(hits.Value().Hits().size() == 1);
            const auto readLater = publication->Read(scope, request.now);
            REQUIRE(readLater.HasValue());
            CHECK(readLater.Value().ReadAt() == request.now);
            REQUIRE(QueryXRPlaneHits(readLater.Value(), request).HasValue());
            request.now = XRRuntimeTime::Create(129).Value();
            RequireFailureIdentity(QueryXRPlaneHits(readLater.Value(), request), XRErrors::TimeDomainIncompatible);
            request.now = XRRuntimeTime::Create(131).Value();
            RequireFailureIdentity(QueryXRPlaneHits(snapshot.Value(), request), XRErrors::TrackingSnapshotStale);
            request.now = sampledAt;

            SECTION("a later read expires an earlier hit without another plane publication") {
                const auto boundary = XRRuntimeTime::Create(130).Value();
                REQUIRE(publication->Publish(scope, boundary, std::span{&plane, 1}).HasValue());
                const auto onTime = publication->Read(scope, boundary);
                REQUIRE(onTime.HasValue());
                CHECK(onTime.Value().RetainsObservation(hits.Value().SampledAt()));

                const auto later = publication->Read(scope, XRRuntimeTime::Create(131).Value());
                REQUIRE(later.HasValue());
                CHECK_FALSE(later.Value().RetainsObservation(hits.Value().SampledAt()));
                CHECK(later.Value().RetainsObservation(boundary));
                CHECK(onTime.Value().RetainsObservation(hits.Value().SampledAt()));
            }
            SECTION("unchanged planes cannot extend the lifetime of earlier samples or hits") {
                const auto boundary = XRRuntimeTime::Create(130).Value();
                const auto later = XRRuntimeTime::Create(140).Value();
                REQUIRE(publication->Publish(scope, boundary, std::span{&plane, 1}).HasValue());
                const auto recent = publication->Read(scope, boundary);
                REQUIRE(recent.HasValue());
                CHECK(recent.Value().RetainsObservation(sampledAt));
                CHECK(snapshot.Value().IsRetained());
                CHECK(hits.Value().IsRetained());

                RequireFailureIdentity(publication->Publish(scope, later, std::array{plane, plane}), XRErrors::TrackingSnapshotInvalid);
                CHECK(snapshot.Value().IsRetained());
                REQUIRE(publication->Publish(scope, later, std::span{&plane, 1}).HasValue());
                CHECK(snapshot.Value().IsAuthorized());
                CHECK(snapshot.Value().Planes().empty());
                CHECK(hits.Value().Hits().empty());
                CHECK_FALSE(recent.Value().RetainsObservation(sampledAt));
                RequireFailureIdentity(QueryXRPlaneHits(snapshot.Value(), request), XRErrors::TrackingSnapshotStale);
                request.now = later;
                REQUIRE(QueryXRPlaneHits(recent.Value(), request).HasValue());
            }
            SECTION("an empty observation withdraws retained geometry without retiring the grant") {
                const auto emptyAt = XRRuntimeTime::Create(110).Value();
                REQUIRE(publication->Publish(scope, emptyAt, {}).HasValue());
                REQUIRE(snapshot.Value().IsAuthorized());
                CHECK(hits.Value().IsAuthorized());
                CHECK_FALSE(hits.Value().IsRetained());
                CHECK(snapshot.Value().Planes().empty());
                CHECK(hits.Value().Hits().empty());
                request.now = emptyAt;
                RequireFailureIdentity(QueryXRPlaneHits(snapshot.Value(), request), XRErrors::TrackingSnapshotStale);
                const auto empty = publication->Read(scope, emptyAt);
                REQUIRE(empty.HasValue());
                const auto miss = QueryXRPlaneHits(empty.Value(), request);
                REQUIRE(miss.HasValue());
                CHECK(miss.Value().Hits().empty());

                const auto recoveredAt = XRRuntimeTime::Create(120).Value();
                REQUIRE(publication->Publish(scope, recoveredAt, std::span{&plane, 1}).HasValue());
                CHECK(publication->Read(scope, recoveredAt).Value().Planes().size() == 1);
                CHECK(snapshot.Value().Planes().empty());
                CHECK(hits.Value().Hits().empty());
            }
            SECTION("losing one plane withdraws prior complete batches without retiring the grant") {
                auto other = plane;
                ++other.id.slot.index;
                other.centerMeters.x = 10;
                const auto expandedAt = XRRuntimeTime::Create(110).Value();
                REQUIRE(publication->Publish(scope, expandedAt, std::array{plane, other}).HasValue());
                CHECK(snapshot.Value().IsRetained());

                const auto lostAt = XRRuntimeTime::Create(120).Value();
                request.now = lostAt;
                SECTION("a different plane remains in the batch") {
                    REQUIRE(publication->Publish(scope, lostAt, std::span{&other, 1}).HasValue());
                }
                SECTION("a new plane reuses the original slot") {
                    auto replacement = plane;
                    ++replacement.id.slot.generation;
                    replacement.centerMeters.x = -10;
                    REQUIRE(publication->Publish(scope, lostAt, std::array{replacement, other}).HasValue());
                }
                CHECK(snapshot.Value().IsAuthorized());
                CHECK_FALSE(snapshot.Value().IsRetained());
                CHECK(hits.Value().Hits().empty());
                RequireFailureIdentity(QueryXRPlaneHits(snapshot.Value(), request), XRErrors::TrackingSnapshotStale);
                const auto replacement = publication->Read(scope, lostAt);
                REQUIRE(replacement.HasValue());
                const auto miss = QueryXRPlaneHits(replacement.Value(), request);
                REQUIRE(miss.HasValue());
                CHECK(miss.Value().Hits().empty());
            }
            SECTION("grant revocation and replacement") {
                publication->Revoke();
                auto replacement = scope;
                replacement.grant = MakeGeneration<XRPlaneGrant>(2);
                REQUIRE(publication->Activate(replacement, limits).HasValue());
                REQUIRE(publication->Publish(replacement, sampledAt, std::span{&plane, 1}).HasValue());
                CHECK(publication->Read(replacement, sampledAt).Value().Planes().size() == 1);
            }
            SECTION("owner destruction") {
                publication.reset();
            }
            if (publication)
                publication->Revoke();
            CHECK(snapshot.Value().Planes().empty());
            CHECK(hits.Value().Hits().empty());
            RequireFailureIdentity(QueryXRPlaneHits(snapshot.Value(), request), XRErrors::PermissionDenied);
        }

        TEST_CASE("XR environment queries evaluate asymmetric extents in the observed plane basis", "[unit][xr][spatial]") {
            const auto session = MakeSession(MakeSystem());
            const XRPlaneScope scope{session,
                                     {{session, {2, 1}}, XRSpaceKind::World, MakeGeneration<XRWorldOriginRevision>(1)},
                                     MakeGeneration<XRPlaneGrant>(1)};
            const auto now = XRRuntimeTime::Create(100).Value();
            XRPlanePublication publication;
            REQUIRE(publication.Activate(scope, {1, Duration::FromNanoseconds(10), Duration::FromNanoseconds(30)}).HasValue());
            const auto orientation = Math::Quaternion::FromAxisAngle({0.0F, 1.0F, 0.0F}, 1.5707963F);
            const XRPlaneObservation plane{.id = {session, {1, 1}},
                                           .centerMeters = {2.0F, 0.0F, 3.0F},
                                           .orientation = orientation,
                                           .extentMeters = {4.0F, 1.0F},
                                           .confidence = XRTrackingConfidence::High};
            REQUIRE(publication.Publish(scope, now, std::span{&plane, 1}).HasValue());
            const auto snapshot = publication.Read(scope, now);
            REQUIRE(snapshot.HasValue());
            XRSpatialHitRequest request{scope,
                                        {{2.25F, 1.0F, 4.5F}, {0.0F, -1.0F, 0.0F}, 0.0F, 2.0F},
                                        now,
                                        Duration::FromNanoseconds(30),
                                        1};
            const auto hit = QueryXRPlaneHits(snapshot.Value(), request);
            REQUIRE(hit.HasValue());
            REQUIRE(hit.Value().Hits().size() == 1);
            CHECK(hit.Value().Hits().front().plane == plane.id);

            request.ray.origin = {3.5F, 1.0F, 3.25F};
            const auto miss = QueryXRPlaneHits(snapshot.Value(), request);
            REQUIRE(miss.HasValue());
            CHECK(miss.Value().Hits().empty());
        }

        TEST_CASE("XR environment queries keep bounded hits at shallow angles", "[unit][xr][spatial]") {
            const auto session = MakeSession(MakeSystem());
            const XRPlaneScope scope{session,
                                     {{session, {2, 1}}, XRSpaceKind::World, MakeGeneration<XRWorldOriginRevision>(1)},
                                     MakeGeneration<XRPlaneGrant>(1)};
            const auto now = XRRuntimeTime::Create(100).Value();
            XRPlanePublication publication;
            REQUIRE(publication.Activate(scope, {1, Duration::FromNanoseconds(10), Duration::FromNanoseconds(30)}).HasValue());
            const XRPlaneObservation plane{.id = {session, {1, 1}},
                                           .centerMeters = {1.0F, 0.0F, 0.0F},
                                           .extentMeters = {1.0F, 1.0F},
                                           .confidence = XRTrackingConfidence::High};
            REQUIRE(publication.Publish(scope, now, std::span{&plane, 1}).HasValue());
            const auto snapshot = publication.Read(scope, now);
            REQUIRE(snapshot.HasValue());
            XRSpatialHitRequest request{scope,
                                        {{0.0F, 1.0e-7F, 0.0F}, {1.0F, -1.0e-7F, 0.0F}, 0.0F, 2.0F},
                                        now,
                                        Duration::FromNanoseconds(30),
                                        1};
            const auto hit = QueryXRPlaneHits(snapshot.Value(), request);
            REQUIRE(hit.HasValue());
            REQUIRE(hit.Value().Hits().size() == 1);
            CHECK(hit.Value().Hits().front().intersection.distance == 1.0F);
            CHECK(hit.Value().Hits().front().intersection.position == plane.centerMeters);

            request.ray.maximumDistance = 0.5F;
            const auto outside = QueryXRPlaneHits(snapshot.Value(), request);
            REQUIRE(outside.HasValue());
            CHECK(outside.Value().Hits().empty());

            request.ray.direction.y = 0.0F;
            request.ray.maximumDistance = 2.0F;
            const auto parallel = QueryXRPlaneHits(snapshot.Value(), request);
            REQUIRE(parallel.HasValue());
            CHECK(parallel.Value().Hits().empty());
        }

        TEST_CASE("XR capability snapshot owns exact immutable versioned evidence", "[unit][xr][capability]") {
            auto descriptor = MakeDescriptor();
            descriptor.contractVersion = {1, 2, 4};
            descriptor.states[static_cast<std::size_t>(XRCapability::Projection)] = XRCapabilityState::Available;
            const auto result = XRCapabilitySnapshot::Create(descriptor);
            REQUIRE(result.HasValue());
            const auto snapshot = result.Value();
            descriptor.states.fill(XRCapabilityState::Denied);

            REQUIRE(snapshot.ContractVersion() == XRContractVersion{1, 2, 4});
            REQUIRE(snapshot.System() == MakeSystem());
            REQUIRE(snapshot.Revision().Value() == 7);
            REQUIRE(snapshot.State(XRCapability::Projection) == XRCapabilityState::Available);
            REQUIRE(snapshot.State(XRCapability::BooleanActions) == XRCapabilityState::Unsupported);
            REQUIRE(snapshot.State(XRCapability::Count) == XRCapabilityState::Unsupported);
            REQUIRE(snapshot.Limits() == XRSystemLimits{4, 32, 64, 8});
            REQUIRE(sizeof(XRCapabilitySnapshot) < 128);
        }

        TEST_CASE("XR capability construction rejects invalid versions identities states and limits", "[unit][xr][capability]") {
            auto invalidVersion = MakeDescriptor();
            invalidVersion.contractVersion = {};
            RequireFailureIdentity(XRCapabilitySnapshot::Create(invalidVersion), XRErrors::ContractVersionInvalid);
            invalidVersion.contractVersion = {2, 0, 0};
            RequireFailureIdentity(XRCapabilitySnapshot::Create(invalidVersion), XRErrors::ContractVersionIncompatible);

            using Mutation = void (*)(XRCapabilityDescriptor &);
            const std::array<Mutation, 11> mutations{
                [](auto &value) {
                value.system = {};
            },
                [](auto &value) {
                value.revision = {};
            },
                [](auto &value) {
                value.states.back() = XRCapabilityState::Count;
            },
                [](auto &value) {
                value.limits.maximumViews = 0;
            },
                [](auto &value) {
                value.limits.maximumViews = XRHardLimits::MaximumViews + 1;
            },
                [](auto &value) {
                value.limits.maximumSpaces = 0;
            },
                [](auto &value) {
                value.limits.maximumSpaces = XRHardLimits::MaximumSpaces + 1;
            },
                [](auto &value) {
                value.limits.maximumActions = 0;
            },
                [](auto &value) {
                value.limits.maximumActions = XRHardLimits::MaximumActions + 1;
            },
                [](auto &value) {
                value.limits.maximumDevices = 0;
            },
                [](auto &value) {
                value.limits.maximumDevices = XRHardLimits::MaximumDevices + 1;
            },
            };
            for (const auto mutate : mutations) {
                auto descriptor = MakeDescriptor();
                mutate(descriptor);
                RequireFailureIdentity(XRCapabilitySnapshot::Create(descriptor), XRErrors::CapabilityDescriptorInvalid);
            }
        }

        TEST_CASE("XR capability admission preserves every actionable availability category", "[unit][xr][capability]") {
            const auto revision = MakeGeneration<XRCapabilityRevision>(7);
            const XRCapabilityRequirement request{.capability = XRCapability::Projection, .views = 2};
            const std::array reasons{
                std::pair{XRCapabilityState::Unavailable, "not currently available"},
                std::pair{XRCapabilityState::PermissionRequired, "permission is required"},
                std::pair{XRCapabilityState::Denied, "permission was denied"},
                std::pair{XRCapabilityState::DependencyMissing, "dependency is missing"},
                std::pair{XRCapabilityState::TemporarilyUnavailable, "temporarily unavailable"},
                std::pair{XRCapabilityState::Lost, "capability was lost"},
                std::pair{XRCapabilityState::DisabledByPolicy, "disabled by policy"},
            };
            for (const auto &[state, reason] : reasons) {
                const auto admitted = AdmitXRCapability(MakeSnapshot(state), MakeSystem(), revision, request);
                RequireFailureIdentity(admitted, XRErrors::OperationUnavailable);
                CHECK(admitted.ErrorValue().message.find(reason) != std::string::npos);
            }
            RequireFailureIdentity(AdmitXRCapability(MakeSnapshot(XRCapabilityState::Unsupported), MakeSystem(), revision, request),
                                   XRErrors::OperationUnsupported);
            RequireFailureIdentity(AdmitXRCapability(MakeSnapshot(XRCapabilityState::Incompatible), MakeSystem(), revision, request),
                                   XRErrors::OperationIncompatible);
            REQUIRE(AdmitXRCapability(MakeSnapshot(XRCapabilityState::Available), MakeSystem(), revision, request).HasValue());
        }

        TEST_CASE("XR capability admission rejects invalid stale replacement and shutdown operations", "[unit][xr][capability]") {
            const auto snapshot = MakeSnapshot(XRCapabilityState::Available);
            const auto revision = snapshot.Revision();
            const XRCapabilityRequirement request{.capability = XRCapability::Projection};
            RequireFailureIdentity(AdmitXRCapability(snapshot, MakeSystem(), {}, request), XRErrors::OperationInvalid);
            RequireFailureIdentity(AdmitXRCapability(snapshot, MakeSystem(), revision, {.capability = XRCapability::Count}),
                                   XRErrors::OperationInvalid);
            RequireFailureIdentity(AdmitXRCapability(snapshot, {}, revision, request), XRErrors::IdentityInvalid);
            RequireFailureIdentity(AdmitXRCapability(snapshot, MakeSystem(2), revision, request), XRErrors::IdentityStale);
            RequireFailureIdentity(AdmitXRCapability(snapshot, MakeSystem(1, 2, 4), revision, request), XRErrors::IdentityStale);
            RequireFailureIdentity(AdmitXRCapability(snapshot, MakeSystem(), MakeGeneration<XRCapabilityRevision>(8), request),
                                   XRErrors::CapabilityStale);

            REQUIRE(snapshot.State(XRCapability::Projection) == XRCapabilityState::Available);
            REQUIRE(snapshot.System().IsValid());
        }

        TEST_CASE("XR capability admission enforces every fixed capacity without partial mutation", "[unit][xr][capability]") {
            const auto snapshot = MakeSnapshot(XRCapabilityState::Available);
            const XRCapabilityRequirement boundary{.capability = XRCapability::Projection,
                                                   .views = 4,
                                                   .spaces = 32,
                                                   .actions = 64,
                                                   .devices = 8};
            REQUIRE(AdmitXRCapability(snapshot, snapshot.System(), snapshot.Revision(), boundary).HasValue());

            const std::array<XRCapabilityRequirement, 4> excessive{
                XRCapabilityRequirement{.capability = XRCapability::Projection, .views = 5},
                XRCapabilityRequirement{.capability = XRCapability::Projection, .spaces = 33},
                XRCapabilityRequirement{.capability = XRCapability::Projection, .actions = 65},
                XRCapabilityRequirement{.capability = XRCapability::Projection, .devices = 9},
            };
            for (const auto &request : excessive)
                RequireFailureIdentity(AdmitXRCapability(snapshot, snapshot.System(), snapshot.Revision(), request),
                                       XRErrors::CapacityExceeded);
        }

        TEST_CASE("XR error registry contribution is complete unique and actionable", "[unit][xr][errors]") {
            const auto descriptors = XRErrors::Descriptors();
            REQUIRE(descriptors.size() == 33);
            std::set<std::string_view> codes;
            for (const auto *descriptor : descriptors) {
                REQUIRE(descriptor != nullptr);
                REQUIRE(descriptor->domain.Value() == "horo.xr");
                REQUIRE(codes.insert(descriptor->code.Value()).second);
                REQUIRE_FALSE(descriptor->summary.empty());
                REQUIRE_FALSE(descriptor->remediationHint.empty());
            }
        }
    }  // namespace
}  // namespace Horo::XR
