#include "Horo/Network/ReplicationInspection.h"
#include "ReplicationDescriptorTestSupport.h"
#include "ReplicationStateCodecTestSupport.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <type_traits>

namespace Horo::Network {
    TEST_CASE("Inspection pages preserve unknown objects, bound fields and reject stale mapping leases", "[network][inspection]") {
        static_assert(std::is_trivially_copyable_v<NetworkObjectPage>);
        const NetworkDiagnosticSource source{1, 2, 9, 4};
        NetworkDebugger debugger;
        REQUIRE(debugger.Begin(source, true));
        auto world = ReplicationWorldLifecycle::Create({.maximumObjects = 36, .maximumRetiredWorlds = 1}).Value();
        const ReplicationWorldActivationDescriptor active{Runtime::SceneRuntimeId{9}, NetworkSessionGeneration::Create(3).Value(),
                                                          ReplicationAuthorityEpoch::Create(4).Value(),
                                                          ReplicationExecutionRole::AuthorityServer, ReplicationWorldPhaseSet::Default()};
        REQUIRE(world.Stage(active).HasValue());
        REQUIRE(world.CommitAtSafePoint(active.scene, active.session).HasValue());
        const auto peer = NetworkPeerId::Create(5).Value();
        std::array<ReplicationInspectionTarget, 35> targets{};
        for (std::uint32_t i = 0; i < targets.size(); ++i) {
            const auto object = NetworkObjectId::Create(active.authority, i + 1, 1).Value();
            const auto schema = TestSupport::SchemaId(i ? 7 : 91);
            NetworkObjectMappingEntry mapping{object, {active.scene, {i, 1}}, {schema, {1, 0}, Runtime::SceneObjectId{i + 100}, {}}, {}};
            REQUIRE(world.RegisterObject(active.scene, active.session, mapping).HasValue());
            targets[i] =
                {{ReplicationRoleRevision::Create(2).Value(), active.session, object, schema, {1, 0}, active.role, std::nullopt, peer},
                 {8},
                 ReplicationFrequency::Dormant};
        }
        auto schema = TestSupport::Schema(7);
        for (unsigned i = 2; i <= 10; ++i)
            schema.fields.push_back(TestSupport::Field(i));
        auto limits = TestSupport::Limits;
        limits.maximumFieldsPerSchema = 10;
        const auto descriptors = BuildReplicationDescriptorSnapshot(std::span{&schema, 1}, limits).Value();
        const auto lease = world.Acquire({active.scene, active.session, Runtime::RuntimePhase::FixedUpdate, 1, {}}).Value();
        const auto stage = [&] {
            return InspectReplicationObjects(debugger, source, lease, peer, targets, descriptors.get());
        };
        REQUIRE(stage());
        REQUIRE(debugger.Publish(source, 1));
        const auto first = debugger.Snapshot();
        REQUIRE(first.objects.size == 32);
        CHECK(first.objects.total == 35);
        CHECK_FALSE(first.objects.records[0].descriptorKnown);
        CHECK(first.objects.records[0].schema == TestSupport::SchemaId(91));
        CHECK(first.objects.records[0].fieldCount == 0);
        const auto &known = first.objects.records[1];
        CHECK(known.descriptorKnown);
        CHECK(known.fieldCount == 10);
        CHECK(known.fields[7].Value() == 8);
        CHECK(known.owner == peer);
        CHECK(known.authoredObject == 101);
        CHECK(known.cadence == NetworkObjectCadence::Dormant);
        CHECK_FALSE(debugger.RequestObjects(source, first.revision, false));
        CHECK_FALSE(debugger.RequestObjects(source, first.revision - 1, true));
        REQUIRE(debugger.RequestObjects(source, first.revision, true));
        REQUIRE(stage());
        REQUIRE(debugger.Publish(source, 2));
        const auto last = debugger.Snapshot();
        CHECK(last.objects.first == 32);
        REQUIRE(last.objects.size == 3);
        CHECK(last.objects.records[2].object == targets[34].binding.object);
        CHECK_FALSE(debugger.RequestObjects(source, last.revision, true));
        REQUIRE(debugger.RequestObjects(source, last.revision, false));
        targets[3].binding.schema = TestSupport::SchemaId(99);
        REQUIRE_FALSE(stage());
        REQUIRE(debugger.Publish(source, 3));
        CHECK(debugger.Snapshot().objects.size == 0);
        targets[3].binding.schema = TestSupport::SchemaId(7);
        REQUIRE(world
                    .RegisterObject(active.scene, active.session,
                                    {NetworkObjectId::Create(active.authority, 36, 1).Value(),
                                     {active.scene, {36, 1}},
                                     {schema.id, {1, 0}, {}, {}},
                                     {}})
                    .HasValue());
        CHECK_FALSE(lease.HasCurrentMapping());
        CHECK_FALSE(stage());
    }

    TEST_CASE("Inspecting a real capture and baseline never extends either lease", "[network][inspection]") {
        using namespace StateCodecTestSupport;
        CodecFixture fixture;
        auto baseline = Ack(fixture.first, *fixture.codec);
        fixture.capture.Capture(2, 2.0);
        const auto latest = fixture.capture.Pin();
        const auto latestPins = latest.use_count();
        const auto baselinePins = fixture.first.use_count();
        const auto descriptor = World();
        const auto lease =
            fixture.capture.lifecycle.Acquire({descriptor.scene, descriptor.session, Runtime::RuntimePhase::NetworkFlush, 2, {}}).Value();
        NetworkDebugger debugger;
        const NetworkDiagnosticSource source{1, 2, descriptor.scene.value, 4};
        REQUIRE(debugger.Begin(source, true));
        auto binding = Recipient();
        const auto peer = *binding.localPeer;
        binding.role = ReplicationExecutionRole::AuthorityServer;
        binding.localPeer.reset();
        const std::array targets{ReplicationInspectionTarget{binding, {4}, ReplicationFrequency::Active, latest.get(), &baseline}};
        REQUIRE(InspectReplicationObjects(debugger, source, lease, peer, targets, latest->Descriptors().get()));
        REQUIRE(debugger.Publish(source, 1));
        const auto page = debugger.Snapshot().objects;
        REQUIRE(page.size == 1);
        CHECK(page.records[0].lastUpdate == 2);
        CHECK(page.records[0].baselineRevision == fixture.first->PublicationRevision());
        CHECK(page.records[0].descriptorKnown);
        CHECK(latest.use_count() == latestPins);
        CHECK(fixture.first.use_count() == baselinePins);
        baseline.roleRevision = ReplicationRoleRevision::Create(2).Value();
        CHECK_FALSE(InspectReplicationObjects(debugger, source, lease, peer, targets));
        REQUIRE(debugger.Publish(source, 2));
        CHECK(debugger.Snapshot().objects.size == 0);
    }

    TEST_CASE("Client inspection cannot relabel a local binding for another recipient", "[network][inspection]") {
        using namespace StateCodecTestSupport;
        auto binding = Recipient();
        const auto peer = *binding.localPeer;
        const auto other = NetworkPeerId::Create(3).Value();
        SECTION("simulated object owned by another peer") {
            binding.autonomousOwner = other;
        }
        SECTION("locally owned autonomous object") {
            binding.role = ReplicationExecutionRole::AutonomousClient;
            binding.autonomousOwner = peer;
        }
        const auto active = World(1, binding.role);
        auto world = ReplicationWorldLifecycle::Create().Value();
        REQUIRE(world.Stage(active).HasValue());
        REQUIRE(world.CommitAtSafePoint(active.scene, active.session).HasValue());
        REQUIRE(world.RegisterObject(active.scene, active.session, Object()).HasValue());
        const auto lease = world.Acquire({active.scene, active.session, Runtime::RuntimePhase::FixedUpdate, 1, {}}).Value();
        NetworkDebugger debugger;
        const NetworkDiagnosticSource source{1, 2, active.scene.value, 4};
        REQUIRE(debugger.Begin(source, true));
        const std::array targets{ReplicationInspectionTarget{binding, {4}, ReplicationFrequency::Active}};
        REQUIRE(InspectReplicationObjects(debugger, source, lease, peer, targets));
        REQUIRE(debugger.Publish(source, 1));
        CHECK(debugger.Snapshot().objects.recipient == peer);
        CHECK_FALSE(InspectReplicationObjects(debugger, source, lease, other, targets));
        REQUIRE(debugger.Publish(source, 2));
        CHECK(debugger.Snapshot().objects.size == 0);
    }

    TEST_CASE("Inspection rejects captures of another live world with identical numeric evidence", "[network][inspection]") {
        using namespace StateCodecTestSupport;
        CodecFixture local;
        CodecFixture other;
        const auto active = World();
        const auto lease =
            local.capture.lifecycle.Acquire({active.scene, active.session, Runtime::RuntimePhase::NetworkFlush, 1, {}}).Value();
        REQUIRE(other.first->IsCurrent());
        REQUIRE(other.first->World().Descriptor() == lease.Descriptor());
        REQUIRE(other.first->World().MappingRevision() == lease.MappingRevision());
        auto binding = Recipient();
        const auto peer = *binding.localPeer;
        binding.role = ReplicationExecutionRole::AuthorityServer;
        binding.localPeer.reset();
        binding.autonomousOwner = NetworkPeerId::Create(3).Value();
        auto baseline = Ack(local.first, *local.codec);
        std::array targets{ReplicationInspectionTarget{binding, {4}, ReplicationFrequency::Active, local.first.get(), &baseline}};
        NetworkDebugger debugger;
        const NetworkDiagnosticSource source{1, 2, active.scene.value, 4};
        REQUIRE(debugger.Begin(source, true));
        REQUIRE(InspectReplicationObjects(debugger, source, lease, peer, targets));
        REQUIRE(debugger.Publish(source, 1));
        CHECK(debugger.Snapshot().objects.records[0].owner == *binding.autonomousOwner);
        SECTION("foreign latest update") {
            targets.front().latest = other.first.get();
        }
        SECTION("foreign acknowledged baseline") {
            baseline = Ack(other.first, *other.codec);
        }
        CHECK_FALSE(InspectReplicationObjects(debugger, source, lease, peer, targets));
        REQUIRE(debugger.Publish(source, 2));
        CHECK(debugger.Snapshot().objects.size == 0);
    }
}  // namespace Horo::Network
