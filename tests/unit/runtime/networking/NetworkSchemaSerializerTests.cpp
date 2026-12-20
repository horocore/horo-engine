#include "NetworkSchemaSerializers.h"
#include "NetworkSchemaTestSupport.h"
#include "NetworkTestUtils.h"
#include "ReplicationDescriptorTestSupport.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <vector>

namespace Horo::Network {
    namespace {
        using Detail::NetworkSchemaSerializerFingerprint;
        using TestSupport::RequireError;

        /** @brief Builds a field referencing the default test adapter. */
        [[nodiscard]] ReplicationDescriptorSnapshotPtr Fields() {
            return BuildReplicationDescriptorSnapshot(std::array{TestSupport::Schema()}, TestSupport::Limits).Value();
        }

        /** @brief Provides inert metadata without a live value codec. */
        [[nodiscard]] ReplicationSerializerDescriptor Adapter() {
            return {.valueType = TestSupport::ValueType(1),
                    .codec = TestSupport::Codec(1),
                    .owner = ModuleId{"game.replication"},
                    .valueKind = ReplicationValueKind::SignedInteger,
                    .quantization = {},
                    .maximumEncodedBytes = 8,
                    .maximumElementCount = 1};
        }

        /** @brief Pins a valid RPC snapshot before testing schema admission independently. */
        [[nodiscard]] RpcDescriptorSnapshotPtr Calls(const ReplicationSerializerDescriptor &adapter) {
            const RpcParameterDescriptor parameter{.id = RpcParameterId::Create(1).Value(),
                                                   .valueType = adapter.valueType,
                                                   .codec = adapter.codec,
                                                   .introducedVersion = {1, 0},
                                                   .requirement = RpcParameterRequirement::Required,
                                                   .limits = {.maximumEncodedBytes = 8, .maximumElementCount = 1},
                                                   .canonicalDefault = {}};
            const RpcDescriptor rpc{.id = RpcId::Create(1).Value(),
                                    .version = {1, 0},
                                    .compatibility = {.minimum = {1, 0}, .maximum = {1, 0}},
                                    .owner = adapter.owner,
                                    .direction = RpcDirection::ClientToAuthority,
                                    .delivery = RpcDelivery::ReliableOrdered,
                                    .target = RpcTarget::Authority,
                                    .permission = RpcCallerPermission::ObjectOwner,
                                    .customPermission = {},
                                    .rateLimit = {.maximumCallsPerSecond = 30, .maximumBurst = 5},
                                    .maximumPayloadBytes = 256,
                                    .parameters = {parameter},
                                    .tombstonedParameters = {}};
            return BuildRpcDescriptorSnapshot(std::array{rpc}, std::array{adapter}).Value();
        }
    }  // namespace

    TEST_CASE("Schema comparison identifies the changed call and parameter without exposing defaults", "[network][schema]") {
        TestSupport::Manifest::WireFixture wire;
        const std::array adapters{Adapter()};
        const auto calls = Calls(adapters.front());
        const auto original = wire.Build(adapters, calls).Value();
        CHECK(original.Compare(wire.Build().Value()) == NetworkSchemaDifference{NetworkSchemaMismatch::Rpc, 1, 0});
        auto rpc = calls->Descriptors().front();
        ++rpc.rateLimit.maximumCallsPerSecond;
        const auto changed = [&] {
            const auto snapshot = BuildRpcDescriptorSnapshot(std::array{rpc}, adapters).Value();
            return wire.Build(adapters, snapshot).Value();
        };
        CHECK(original.Compare(changed()) == NetworkSchemaDifference{NetworkSchemaMismatch::Rpc, 1, 0});
        rpc.parameters.front().id = RpcParameterId::Create(2).Value();
        CHECK(original.Compare(changed()) == NetworkSchemaDifference{NetworkSchemaMismatch::Parameter, 1, 1});
        CHECK(original.HandshakeFingerprint() != changed().HandshakeFingerprint());
    }

    TEST_CASE("RPC schema diagnostics identify the first divergent retired parameter in either direction", "[network][schema]") {
        TestSupport::Manifest::WireFixture wire;
        const std::array adapters{Adapter()};
        auto rpc = Calls(adapters.front())->Descriptors().front();
        const auto build = [&] {
            const auto snapshot = BuildRpcDescriptorSnapshot(std::array{rpc}, adapters).Value();
            return wire.Build(adapters, snapshot).Value();
        };
        const auto common = RpcParameterId::Create(3).Value();
        rpc.tombstonedParameters = {common, RpcParameterId::Create(57).Value()};
        const auto left = build();
        rpc.tombstonedParameters = {RpcParameterId::Create(41).Value(), common};
        const auto right = build();
        CHECK(left.Compare(right) == NetworkSchemaDifference{NetworkSchemaMismatch::Parameter, 1, 41});
        CHECK(right.Compare(left) == left.Compare(right));
        rpc.tombstonedParameters = {common};
        CHECK(left.Compare(build()) == NetworkSchemaDifference{NetworkSchemaMismatch::Parameter, 1, 57});
    }

    TEST_CASE("A declared RPC needs one exact delivery mode across packages and installed providers", "[network][schema][rpc_delivery]") {
        using namespace TestSupport::Manifest;
        WireFixture wire;
        const std::array adapters{Adapter()};
        const auto ordered = Calls(adapters.front())->Descriptors().front();
        auto unreliable = ordered;
        unreliable.id = RpcId::Create(2).Value();
        unreliable.delivery = RpcDelivery::Unreliable;
        const auto rpcs = BuildRpcDescriptorSnapshot(std::array{unreliable, ordered}, adapters).Value();
        const auto schema = wire.Build(adapters, rpcs).Value();
        Fixture client(schema.HandshakeFingerprint()), server(schema.HandshakeFingerprint());
        server.selection.role = NetworkProjectRole::DedicatedServer;
        constexpr auto unordered = static_cast<std::size_t>(DeliveryPolicy::UnreliableUnordered);
        constexpr auto sequenced = static_cast<std::size_t>(DeliveryPolicy::UnreliableSequenced);
        constexpr auto available = TransportSupport::Available;
        const auto enable = [&](Fixture &fixture, const std::size_t mode) {
            fixture.product.providers[0].capabilities.delivery[mode] = available;
            fixture.inventory.providers[0] = fixture.product.providers[0];
            fixture.host.providers[0].capabilities.delivery[mode] = available;
        };

        SECTION("reliable delivery alone cannot satisfy the second RPC") {
            REQUIRE(client.Assess().Admitted());
            RequireError(schema.Manifest(wire.Candidate(client)), NetworkErrors::TransportDeliveryUnsupported);
        }
        enable(client, unordered);
        client.host.providers[0].capabilities.delivery[sequenced] = available;
        SECTION("installation and package expose different unreliable modes") {
            client.host.providers[0].capabilities.delivery[unordered] = TransportSupport::Unavailable;
            REQUIRE(client.Assess().Admitted());
            RequireError(schema.Manifest(wire.Candidate(client)), NetworkErrors::TransportDeliveryUnsupported);
        }
        SECTION("reliable unordered is no substitute for reliable ordered delivery") {
            constexpr auto reliable = static_cast<std::size_t>(DeliveryPolicy::ReliableOrdered);
            auto settings = ParseNetworkProjectSettings(SerializeNetworkProjectSettings(client.project)).Value();
            settings.transport.capabilities.requiredDelivery[reliable] = false;
            settings.transport.capabilities.requiredDelivery[unordered] = true;
            client.project = NetworkProjectSettings::Create(settings).Value();
            client.product.providers[0].capabilities.delivery[reliable] = TransportSupport::Unsupported;
            client.host.providers[0].capabilities.delivery[reliable] = TransportSupport::Unsupported;
            enable(client, static_cast<std::size_t>(DeliveryPolicy::ReliableUnordered));
            REQUIRE(client.Assess().Admitted());
            RequireError(schema.Manifest(wire.Candidate(client)), NetworkErrors::TransportDeliveryUnsupported);
        }
        enable(server, sequenced);
        const auto left = wire.Candidate(client);
        const auto right = wire.Candidate(server);
        const auto compare = [&] {
            const auto a = schema.Manifest(left);
            const auto b = schema.Manifest(right);
            REQUIRE(a.HasValue());
            REQUIRE(b.HasValue());
            return CompareNetworkSchemaManifests(schema, left, a.Value(), schema, right, b.Value()).Value();
        };
        SECTION("each candidate separately supports the RPC but the pair has no shared delivery") {
            CHECK(compare() == NetworkSchemaDifference{NetworkSchemaMismatch::Provider, 2, 0});
        }
        SECTION("revalidation distinguishes lost delivery support from changed manifest bytes") {
            enable(server, unordered);
            const auto a = schema.Manifest(left).Value();
            const auto b = schema.Manifest(right).Value();
            const auto revalidate = [&] {
                return CompareNetworkSchemaManifests(schema, wire.Candidate(client), a, schema, wire.Candidate(server), b);
            };
            REQUIRE(revalidate().Value().kind == NetworkSchemaMismatch::None);
            const auto loseDelivery = [&](Fixture &fixture) {
                auto &delivery = fixture.host.providers[0].capabilities.delivery;
                delivery[unordered] = delivery[sequenced] = TransportSupport::Unavailable;
                REQUIRE(fixture.Assess().Admitted());
                RequireError(schema.Manifest(wire.Candidate(fixture)), NetworkErrors::TransportDeliveryUnsupported);
                RequireError(revalidate(), NetworkErrors::TransportDeliveryUnsupported);
            };
            SECTION("client installation") {
                loseDelivery(client);
            }
            SECTION("server installation") {
                loseDelivery(server);
            }
            SECTION("changed manifest bytes") {
                RequireError(CompareNetworkSchemaManifests(schema, left, a + " ", schema, right, b),
                             NetworkErrors::NetworkTargetManifestInvalid);
                RequireError(CompareNetworkSchemaManifests(schema, left, a, schema, right, b + " "),
                             NetworkErrors::NetworkTargetManifestInvalid);
            }
        }
        SECTION("both support unordered delivery") {
            enable(server, unordered);
            CHECK(compare().kind == NetworkSchemaMismatch::None);
        }
        SECTION("both support sequenced delivery") {
            enable(client, sequenced);
            CHECK(compare().kind == NetworkSchemaMismatch::None);
        }
    }

    TEST_CASE("Network schema binds the exact serializer union independent of contribution order", "[network][schema]") {
        const auto fields = Fields();
        const auto field = Adapter();
        const auto shared = Calls(field);
        const auto digest = NetworkSchemaSerializerFingerprint(fields, {}, std::array{field}).Value();
        REQUIRE(FormatSha256(digest) == "sha256:b160cd066d810c88f4076d42913996a9c47b5932eb9dbbdc8cb5115a6e0bf075");
        REQUIRE(NetworkSchemaSerializerFingerprint({}, {}, {}).Value() != digest);
        REQUIRE(NetworkSchemaSerializerFingerprint({}, shared, std::array{field}).Value() == digest);
        REQUIRE(NetworkSchemaSerializerFingerprint(fields, shared, std::array{field}).Value() == digest);

        auto rpc = field;
        rpc.owner = ModuleId{"game.rpc"};
        const auto calls = Calls(rpc);
        const auto combined = NetworkSchemaSerializerFingerprint(fields, calls, std::array{field, rpc}).Value();
        REQUIRE(combined != digest);
        REQUIRE(NetworkSchemaSerializerFingerprint(fields, calls, std::array{rpc, field}).Value() == combined);
        RequireError(NetworkSchemaSerializerFingerprint(fields, calls, std::array{rpc}), NetworkErrors::ReplicationSerializerUnknown);
        RequireError(NetworkSchemaSerializerFingerprint(fields, calls, std::array{field}), NetworkErrors::RpcParameterUnsupported);
        RequireError(NetworkSchemaSerializerFingerprint(fields, {}, std::array{field, rpc}), NetworkErrors::ReplicationSerializerInvalid);
        RequireError(NetworkSchemaSerializerFingerprint({}, {}, std::array{field}), NetworkErrors::ReplicationSerializerInvalid);
        RequireError(NetworkSchemaSerializerFingerprint(fields, {}, std::array{field, field}),
                     NetworkErrors::ReplicationSerializerConflict);
        auto conflicting = field;
        ++conflicting.maximumEncodedBytes;
        RequireError(NetworkSchemaSerializerFingerprint(fields, {}, std::array{field, conflicting}),
                     NetworkErrors::ReplicationSerializerConflict);
    }

    TEST_CASE("Network schema fingerprints wire policy invisible to the RPC declaration", "[network][schema]") {
        auto adapter = Adapter();
        const auto calls = Calls(adapter);
        const auto fingerprint = [&] {
            return NetworkSchemaSerializerFingerprint({}, calls, std::array{adapter}).Value();
        };
        const auto exact = fingerprint();
        adapter.quantization.step = -0.0;
        REQUIRE(fingerprint() == exact);
        ++adapter.maximumEncodedBytes;
        REQUIRE(fingerprint() != exact);
        adapter = Adapter();
        ++adapter.maximumElementCount;
        REQUIRE(fingerprint() != exact);
        adapter = Adapter();
        adapter.valueKind = ReplicationValueKind::FloatingPoint;
        const auto floating = fingerprint();
        REQUIRE(floating != exact);
        adapter.quantization = {ReplicationQuantizationMode::NearestStep, 0.5};
        const auto rounded = fingerprint();
        REQUIRE(rounded != floating);
        adapter.quantization.step = 0.25;
        REQUIRE(fingerprint() != rounded);
        REQUIRE(Calls(adapter)->Fingerprint() == calls->Fingerprint());
    }

    TEST_CASE("Network schema revalidates inert serializer bounds and bindings", "[network][schema]") {
        const auto fields = Fields();
        const auto calls = Calls(Adapter());
        auto adapter = Adapter();
        const auto check = [&] {
            return NetworkSchemaSerializerFingerprint(fields, {}, std::array{adapter});
        };
        adapter.codec = TestSupport::Codec(2);
        RequireError(check(), NetworkErrors::ReplicationSerializerUnknown);
        adapter = Adapter();
        adapter.valueType = TestSupport::ValueType(2);
        RequireError(check(), NetworkErrors::ReplicationSerializerUnknown);
        adapter = Adapter();
        adapter.maximumEncodedBytes = 7;
        RequireError(check(), NetworkErrors::ReplicationSerializerCapacityExceeded);
        RequireError(NetworkSchemaSerializerFingerprint({}, calls, std::array{adapter}), NetworkErrors::RpcParameterUnsupported);
        adapter.maximumEncodedBytes = ReplicationSerializerRegistryLimits{}.maximumEncodedBytes + 1;
        RequireError(check(), NetworkErrors::ReplicationSerializerInvalid);
        adapter = Adapter();
        adapter.valueKind = ReplicationValueKind::Count;
        RequireError(check(), NetworkErrors::ReplicationSerializerInvalid);
        adapter = Adapter();
        adapter.maximumElementCount = ReplicationSerializerRegistryLimits{}.maximumElementCount + 1;
        RequireError(check(), NetworkErrors::ReplicationSerializerInvalid);
        adapter.maximumElementCount = 0;
        RequireError(check(), NetworkErrors::ReplicationSerializerInvalid);
        adapter = Adapter();
        adapter.owner.value = "game..rpc";
        RequireError(check(), NetworkErrors::ReplicationSerializerInvalid);
        adapter.owner.value.assign(RpcDescriptorLimits{}.maximumOwnerIdentityBytes + 1, 'a');
        RequireError(check(), NetworkErrors::ReplicationSerializerCapacityExceeded);
        adapter = Adapter();
        adapter.quantization.step = 1.0;
        RequireError(check(), NetworkErrors::ReplicationSerializerInvalid);
        adapter.quantization.mode = ReplicationQuantizationMode::NearestStep;
        RequireError(check(), NetworkErrors::ReplicationSerializerInvalid);
        adapter.valueKind = ReplicationValueKind::FloatingPoint;
        for (const double step : {0.0, -1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
            adapter.quantization.step = step;
            RequireError(check(), NetworkErrors::ReplicationSerializerInvalid);
        }
        const std::vector<ReplicationSerializerDescriptor> excessive(ReplicationSerializerRegistryLimits{}.maximumSerializers + 1);
        RequireError(NetworkSchemaSerializerFingerprint({}, {}, excessive), NetworkErrors::ReplicationSerializerCapacityExceeded);
    }
}  // namespace Horo::Network
