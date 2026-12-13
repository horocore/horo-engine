#include "Horo/Physics/PhysicsCollisionSchema.h"
#include "PhysicsStateWorldTestSupport.h"
#include "PhysicsWorldInternal.h"
#include "state/envelope/PhysicsStateEnvelope.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <thread>
#include <vector>

namespace Horo::Physics::StateTest {
    TEST_CASE("Physics admission and restore share the captured inclusive local origin bounds", "[physics][native][state][origin]") {
        auto settings = StateWorldSettings().Values();
        constexpr float extent = 16.0F;
        settings.bounds = {.localHalfExtentMeters = extent, .dynamicContactRadiusMeters = 8.0F};
        WorldFixture fixture{Take(PhysicsWorldSettings::Capture(settings))};
        CHECK(fixture.runtime->Capability(PhysicsCapability::OriginRebasing) == PhysicsCapabilitySupport::Unsupported);
        static_cast<void>(fixture.Configure());
        const auto checkpoint = fixture.Capture();
        const auto before = fixture.world->PublishedTick();
        const float outside = std::nextafter(extent, std::numeric_limits<float>::infinity());
        PhysicsSceneBodyDescriptor body;
        body.body.shape = fixture.shapes[1].shape;
        body.body.pose.translation = {extent, -extent, extent};
        auto invalid = body;
        invalid.body.pose.translation.x = outside;
        Test::RequireError(fixture.world->CreateSceneBody(invalid), PhysicsErrors::DescriptorInvalid);
        invalid.body.pose.translation = {0, -outside, 0};
        Test::RequireError(fixture.world->PrepareSceneBodies(std::array{body, invalid}), PhysicsErrors::DescriptorInvalid);
        const std::array shapes{PhysicsSceneGroupShape{PhysicsShapeDescriptor{PhysicsBoxShape{}}}};
        invalid.body.pose.translation = {0, 0, outside};
        Test::RequireError(fixture.world->PrepareSceneGroup(shapes, std::array{PhysicsSceneGroupBody{invalid, 0}}),
                           PhysicsErrors::DescriptorInvalid);
        PhysicsQueryFixtureDescriptor query;
        query.shape = PhysicsSphereShape{.25F};
        query.pose.translation = {-outside, 0, 0};
        query.layer = fixture.schema->Layers().front().id;
        query.profile = fixture.schema->DefaultProfile();
        query.channel = fixture.schema->QueryChannels().front().id;
        Test::RequireError(fixture.world->CreateQueryFixture(query), PhysicsErrors::DescriptorInvalid);
        REQUIRE(SamePublication(fixture.world->PublishedTick(), before));
        REQUIRE(std::ranges::equal(fixture.Capture()->Bytes(), checkpoint->Bytes()));
        auto restore = Take(fixture.world->PrepareStateRestore(checkpoint));
        Check(restore.ValidatePublication());
        restore.Publish();
        query.pose.translation = {-extent, 0, 0};
        const auto admitted = Take(fixture.world->CreateQueryFixture(query));
        Check(fixture.world->DestroyQueryFixture(admitted));
        REQUIRE(fixture.world->CreateSceneBody(body).HasValue());
    }

    TEST_CASE("Real Physics restore cancellation preserves last-good state and validation is the explicit same-fence claim",
              "[physics][native][state][cancel]") {
        WorldFixture fixture;
        static_cast<void>(fixture.Configure());
        auto checkpoint = fixture.Capture();
        fixture.Advance();
        const auto lastGood = fixture.world->PublishedTick();
        CancellationSource cancelled;
        cancelled.RequestCancellation();
        Test::RequireError(fixture.world->PrepareStateRestore(checkpoint, cancelled.Token()), PhysicsErrors::StateCancelled);
        CHECK(SamePublication(fixture.world->PublishedTick(), lastGood));
        CancellationSource beforeClaim;
        std::optional<PhysicsStateRestoreCandidate> rejected{Take(fixture.world->PrepareStateRestore(checkpoint, beforeClaim.Token()))};
        beforeClaim.RequestCancellation();
        Test::RequireError(rejected->ValidatePublication(), PhysicsErrors::StateCancelled);
        CHECK(SamePublication(fixture.world->PublishedTick(), lastGood));
        rejected.reset();
        CancellationSource afterClaim;
        auto committed = Take(fixture.world->PrepareStateRestore(checkpoint, afterClaim.Token()));
        Check(committed.ValidatePublication());
        afterClaim.RequestCancellation();
        committed.Publish();
        CHECK(fixture.world->PublishedTick().completedTick == checkpoint->World().completedTick);
        CHECK(fixture.world->PublishedTick().publicationRevision == lastGood.publicationRevision + 1);
    }

    TEST_CASE("Real Physics restore publication rejects foreign threads and preserves owner admission",
              "[physics][native][state][affinity]") {
        WorldFixture fixture;
        static_cast<void>(fixture.Configure());
        auto checkpoint = fixture.Capture();
        fixture.Advance();
        const auto lastGood = fixture.world->PublishedTick();
        auto candidate = Take(fixture.world->PrepareStateRestore(checkpoint));
        std::optional<Result<void>> foreignResult;
        std::thread foreign([&] {
            foreignResult.emplace(candidate.ValidatePublication());
        });
        foreign.join();
        REQUIRE(foreignResult.has_value());
        Test::RequireError(*foreignResult, PhysicsErrors::ThreadAffinityViolation);
        CHECK(SamePublication(fixture.world->PublishedTick(), lastGood));
        Check(candidate.ValidatePublication());
        candidate.Publish();
        CHECK(fixture.world->PublishedTick().completedTick == checkpoint->World().completedTick);
        CHECK(fixture.world->PublishedTick().publicationRevision == lastGood.publicationRevision + 1);
    }

    TEST_CASE("Real Physics abandoned foreign restore handle cannot publish a recycled attempt and overlap is bounded",
              "[physics][native][state][lifetime]") {
        WorldFixture fixture;
        static_cast<void>(fixture.Configure());
        auto checkpoint = fixture.Capture();
        const auto unchanged = fixture.world->PublishedTick();
        auto moved = Take(fixture.world->PrepareStateRestore(checkpoint));
        std::thread foreign([owned = std::move(moved)]() mutable {
        });
        foreign.join();
        Test::RequireError(moved.ValidatePublication(), PhysicsErrors::InvalidState);
        auto current = Take(fixture.world->PrepareStateRestore(checkpoint));
        Test::RequireError(fixture.world->PrepareStateRestore(checkpoint), PhysicsErrors::CapacityExceeded);
        CHECK(SamePublication(fixture.world->PublishedTick(), unchanged));
        Check(current.ValidatePublication());
        current.Publish();
        CHECK(fixture.world->PublishedTick().publicationRevision == unchanged.publicationRevision + 1);
    }

    TEST_CASE("Real Physics restore rejects intervening publication and immutable topology changes without touching the current world",
              "[physics][native][state][stale]") {
        WorldFixture fixture;
        static_cast<void>(fixture.Configure());
        auto checkpoint = fixture.Capture();
        std::optional<PhysicsStateRestoreCandidate> old{Take(fixture.world->PrepareStateRestore(checkpoint))};
        fixture.Advance();
        const auto newer = fixture.world->PublishedTick();
        Test::RequireError(old->ValidatePublication(), PhysicsErrors::CapabilityStale);
        CHECK(SamePublication(fixture.world->PublishedTick(), newer));
        old.reset();
        Take(fixture.world->CreateSceneShape(PhysicsSphereShape{.25F}));
        const auto edited = fixture.world->PublishedTick();
        Test::RequireError(fixture.world->PrepareStateRestore(checkpoint), PhysicsErrors::CapabilityStale);
        CHECK(SamePublication(fixture.world->PublishedTick(), edited));
    }

    TEST_CASE("Real Physics restore rechecks pending scene retirement before swapping the native owner",
              "[physics][native][state][retirement]") {
        WorldFixture fixture;
        static_cast<void>(fixture.Configure());
        auto checkpoint = fixture.Capture();
        fixture.Advance();
        const auto current = fixture.world->PublishedTick();
        auto restore = Take(fixture.world->PrepareStateRestore(checkpoint));
        const auto body = fixture.bodies[1].body;
        auto group = Take(fixture.world->PrepareSceneGroup({}, {}));
        Check(group->PrepareRetirement(std::array{body}, {}, {}));
        Test::RequireError(restore.ValidatePublication(), PhysicsErrors::InvalidState);
        CHECK(SamePublication(fixture.world->PublishedTick(), current));
        REQUIRE(fixture.world->ReadSceneBodyReconciliation(body).HasValue());
        Check(group->ValidatePublication());

        SECTION("Aborting the group permits a fresh validation of the same restore") {
            group.reset();
            Check(restore.ValidatePublication());
            restore.Publish();
            CHECK(fixture.world->PublishedTick().completedTick == checkpoint->World().completedTick);
            CHECK(fixture.world->PublishedTick().publicationRevision == current.publicationRevision + 1);
            REQUIRE(fixture.world->ReadSceneBodyReconciliation(body).HasValue());
        }
        SECTION("Publishing the group permanently invalidates the old restore") {
            group->Publish();
            const auto retired = fixture.world->PublishedTick();
            REQUIRE(retired.publicationRevision == current.publicationRevision + 1);
            Test::RequireError(restore.ValidatePublication(), PhysicsErrors::CapabilityStale);
            CHECK(SamePublication(fixture.world->PublishedTick(), retired));
            Test::RequireError(fixture.world->ReadSceneBodyReconciliation(body), PhysicsErrors::HandleStale);
        }
    }

    TEST_CASE("Snapshot-bound worlds refuse transient velocity drive caps without changing resident joint state",
              "[physics][native][state][velocity-drive]") {
        WorldFixture fixture;
        PhysicsConstraintDescriptor joint;
        joint.first.body = fixture.bodies[1].body;
        joint.parameters = PhysicsHingeConstraint{};
        const auto hinge = Take(fixture.world->CreateSceneConstraint(joint));
        const auto before = Take(fixture.world->ReadSceneJointState(hinge));
        Test::RequireError(fixture.world->ConfigureJointVelocityDrive(hinge, PhysicsHingeVelocityDrive{1, 1}),
                           PhysicsErrors::ProfileUnsupported);
        CHECK(Take(fixture.world->ReadSceneJointState(hinge)).coordinate == before.coordinate);
        Check(fixture.world->DestroySceneConstraint(hinge));
        static_cast<void>(fixture.Configure());
        REQUIRE(fixture.Capture().IsValid());
    }

    TEST_CASE("Required state tracking refuses unencodable joints before direct or grouped publication",
              "[physics][native][state][multi-axis]") {
        WorldFixture fixture;
        PhysicsConstraintDescriptor joint;
        joint.first.body = fixture.bodies[1].body;
        joint.parameters = PhysicsConeTwistConstraint{};
        Test::RequireError(fixture.world->CreateSceneConstraint(joint), PhysicsErrors::OperationUnsupported);
        {
            auto group = Take(fixture.world->PrepareSceneGroup({}, {}));
            joint.parameters = PhysicsSixDofConstraint{};
            Test::RequireError(group->PrepareConstraints(std::array{joint}), PhysicsErrors::OperationUnsupported);
        }
        static_cast<void>(fixture.Configure());
        REQUIRE(fixture.Capture().IsValid());
    }

    TEST_CASE("Snapshot restore admits only command counts within the target world's per-tick budget",
              "[physics][native][state][bounds]") {
        auto descriptor = StateWorldSettings().Values();
        constexpr std::uint32_t limit = 3;
        descriptor.budgets.maximumCommandsPerTick = limit;
        WorldFixture fixture{Take(PhysicsWorldSettings::Capture(descriptor))};
        static_cast<void>(fixture.Configure(2));
        const auto checkpoint = fixture.Capture();
        const auto before = fixture.world->PublishedTick();
        auto header = Take(StateDetail::InspectSnapshotEnvelope(checkpoint->Bytes())).header;
        std::vector<std::byte> bytes(checkpoint->Bytes().begin(), checkpoint->Bytes().end());
        const auto setCount = [&](std::uint32_t count) {
            header.appliedCommands = count;
            StateDetail::Wire writer{std::span{bytes}.first(StateDetail::SnapshotHeader::Bytes)};
            StateDetail::SnapshotHeaderFields(writer, header);
            REQUIRE(writer.Complete());
        };
        for (const auto count : {limit + 1U, std::numeric_limits<std::uint32_t>::max()}) {
            CAPTURE(count);
            setCount(count);
            Test::RequireError(fixture.world->DecodeStateSnapshot(bytes), PhysicsErrors::CapacityExceeded);
            REQUIRE(SamePublication(fixture.world->PublishedTick(), before));
        }
        setCount(limit);
        auto decoded = Take(fixture.world->DecodeStateSnapshot(bytes));
        auto restore = Take(fixture.world->PrepareStateRestore(decoded));
        Check(restore.ValidatePublication());
        restore.Publish();
        CHECK(fixture.world->PublishedTick().appliedCommands == limit);
        CHECK(fixture.world->PublishedTick().publicationRevision == before.publicationRevision + 1);
    }

    TEST_CASE("Real Physics snapshot slots reject capacity without overwriting old leases and recycle only after their readers drop",
              "[physics][native][state][slots]") {
        WorldFixture fixture;
        static_cast<void>(fixture.Configure(2));
        auto first = fixture.Capture();
        auto second = fixture.Capture();
        const std::vector<std::byte> bytes(first->Bytes().begin(), first->Bytes().end());
        Test::RequireError(fixture.world->CaptureState(), PhysicsErrors::CapacityExceeded);
        auto copy = first;
        first = {};
        Test::RequireError(fixture.world->CaptureState(), PhysicsErrors::CapacityExceeded);
        copy = {};
        fixture.Advance();
        auto replacement = fixture.Capture();
        CHECK(replacement->World().completedTick != second->World().completedTick);
        CHECK(std::ranges::equal(second->Bytes(), bytes));
    }

    TEST_CASE("Real Physics static image admission rejects an unimplemented dynamic-module lifetime profile before any world exists",
              "[physics][native][state][compatibility]") {
        auto runtime = Take(PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical));
        CHECK(runtime->Capability(PhysicsCapability::StateSnapshots) == PhysicsCapabilitySupport::Unavailable);
        CHECK(runtime->Capability(PhysicsCapability::AtomicStateRestore) == PhysicsCapabilitySupport::Unavailable);
        auto binding = ActualStaticBinding();
        binding.lifetime = PhysicsStateCodeLifetime::ModuleLease;
        Test::RequireError(runtime->BindStateSnapshotBuild(binding, StateRuntimeBudget(2, 128U * 1024U * 1024U)),
                           PhysicsErrors::CapabilityUnavailable);
        CHECK(runtime->State() == PhysicsRuntimeState::Ready);
        binding.lifetime = PhysicsStateCodeLifetime::ProcessStatic;
        Check(runtime->BindStateSnapshotBuild(binding, StateRuntimeBudget(2, 128U * 1024U * 1024U)));
        CHECK(runtime->Capability(PhysicsCapability::StateSnapshots) == PhysicsCapabilitySupport::Available);
        CHECK(runtime->Capability(PhysicsCapability::AtomicStateRestore) == PhysicsCapabilitySupport::Available);
        runtime->Shutdown();
        CHECK(runtime->Capability(PhysicsCapability::StateSnapshots) == PhysicsCapabilitySupport::Unavailable);
    }

    TEST_CASE("Real Physics quarantine changes retained topology and cannot silently resurrect an older checkpoint body",
              "[physics][native][state][quarantine]") {
        auto descriptor = StateWorldSettings().Values();
        descriptor.nonFinitePolicy = PhysicsNonFinitePolicy::QuarantineBody;
        WorldFixture fixture{Take(PhysicsWorldSettings::Capture(descriptor))};
        static_cast<void>(fixture.Configure());
        auto checkpoint = fixture.Capture();
        REQUIRE(PhysicsWorldContainmentTestAccess::Inject(*fixture.world, fixture.bodies[1].body, std::numeric_limits<float>::quiet_NaN()));
        fixture.Advance();
        const auto current = fixture.world->PublishedTick();
        CHECK(fixture.world->State() == PhysicsWorldState::ActiveSolver);
        Test::RequireError(fixture.world->PrepareStateRestore(checkpoint), PhysicsErrors::CapabilityStale);
        Test::RequireError(fixture.world->CaptureState(), PhysicsErrors::CapabilityStale);
        CHECK(SamePublication(fixture.world->PublishedTick(), current));
        CHECK(checkpoint->Solver().bodies.size() == 3);
    }

    TEST_CASE("Real Physics restore preserves receiving nonreuse authority after an equivalent transient topology roundtrip",
              "[physics][native][state][identity]") {
        WorldFixture fixture;
        static_cast<void>(fixture.Configure());
        auto checkpoint = fixture.Capture();
        PhysicsQueryFixtureDescriptor descriptor;
        descriptor.shape = PhysicsSphereShape{.25F};
        descriptor.pose.translation = {10, 10, 0};
        descriptor.layer = fixture.schema->Layers().front().id;
        descriptor.profile = fixture.schema->DefaultProfile();
        descriptor.channel = fixture.schema->QueryChannels().front().id;
        const auto retired = Take(fixture.world->CreateQueryFixture(descriptor));
        Check(fixture.world->DestroyQueryFixture(retired));
        fixture.Advance();
        auto candidate = Take(fixture.world->PrepareStateRestore(checkpoint));
        Check(candidate.ValidatePublication());
        candidate.Publish();
        const auto next = Take(fixture.world->CreateQueryFixture(descriptor));
        CHECK(next.body != retired.body);
        CHECK(next.shape != retired.shape);
        CHECK(next.body.slot.index > retired.body.slot.index);
        CHECK(next.body.slot.generation > retired.body.slot.generation);
    }
}  // namespace Horo::Physics::StateTest
