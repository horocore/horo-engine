#include "Horo/Network/NetworkSchemaManifest.h"
#include "Horo/Network/NetworkTargetCapabilities.h"
#include "NetworkProjectSettingsTestSupport.h"
#include "NetworkSchemaTestSupport.h"
#include "ReplicationDescriptorTestSupport.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>
#include <string>

namespace {
    using namespace Horo::Network;

    using namespace Horo::Network::TestSupport::Manifest;

    TEST_CASE("Required wire features are canonical and gate the selected package version", "[network][schema]") {
        WireFixture wire;
        wire.families[0].versions.maximum = {1, 1};
        const auto first = TestSupport::WireIdentity<ProtocolFeatureId>(1);
        const auto second = TestSupport::WireIdentity<ProtocolFeatureId>(2);
        std::array<FeatureIdentityDescriptor, 2> features{{{wire.policy.protocol, first, {1, 0}}, {wire.policy.protocol, second, {1, 1}}}};
        std::array required{first, second};
        const NetworkSchemaDeclarations input{{wire.families, wire.messages, features, {}},
                                              {wire.codecs, {}},
                                              wire.capture,
                                              {},
                                              {},
                                              required};
        const auto schema = NetworkWireSchema::Build(input).Value();
        std::ranges::reverse(required);
        CHECK(schema.Digest() == NetworkWireSchema::Build(input).Value().Digest());
        Fixture fixture(schema.HandshakeFingerprint());
        auto project = ParseNetworkProjectSettings(SerializeNetworkProjectSettings(fixture.project)).Value();
        project.protocol.supportedVersions = wire.families[0].versions;
        fixture.project = NetworkProjectSettings::Create(project).Value();
        fixture.product.protocol = fixture.inventory.protocol = fixture.host.protocol = project.protocol;
        REQUIRE(fixture.Assess().Admitted());
        CHECK(schema.Manifest(wire.Candidate(fixture)).HasError());
        fixture.selection.protocolVersion = {1, 1};
        CHECK(schema.Manifest(wire.Candidate(fixture)).HasValue());
        required[0] = required[1];
        CHECK(NetworkWireSchema::Build(input).HasError());
        required[0] = TestSupport::WireIdentity<ProtocolFeatureId>(3);
        CHECK(NetworkWireSchema::Build(input).HasError());
    }

    TEST_CASE("Schema comparison diagnoses stable field identities and separates serializer changes", "[network][schema]") {
        WireFixture wire;
        auto schema = TestSupport::Schema();
        const auto capture = [&] {
            wire.inventory.declarations = {{schema}};
            wire.capture = ReplicationMetadataCapture::Build(wire.inventory, std::array{schema}, std::array{schema.owner}).Value();
        };
        capture();
        std::array adapters{ReplicationSerializerDescriptor{.valueType = TestSupport::ValueType(1),
                                                            .codec = TestSupport::Codec(1),
                                                            .owner = schema.owner,
                                                            .valueKind = ReplicationValueKind::SignedInteger,
                                                            .quantization = {},
                                                            .maximumEncodedBytes = 8,
                                                            .maximumElementCount = 1}};
        REQUIRE(wire.Build().HasError());
        const auto first = wire.Build(adapters).Value();
        adapters[0].valueKind = ReplicationValueKind::UnsignedInteger;
        CHECK(first.Compare(wire.Build(adapters).Value()).kind == NetworkSchemaMismatch::Serializer);
        schema.fields[0].condition = ReplicationCondition::OwnerOnly;
        capture();
        const auto second = wire.Build(adapters).Value();
        CHECK(first.Compare(second) == NetworkSchemaDifference{NetworkSchemaMismatch::Field, 10, 1});
        CHECK(second.Compare(first) == first.Compare(second));
        schema.tombstonedFields = {TestSupport::FieldIdValue(90), TestSupport::FieldIdValue(41)};
        capture();
        const auto retired = wire.Build(adapters).Value();
        CHECK(second.Compare(retired) == NetworkSchemaDifference{NetworkSchemaMismatch::Field, 10, 41});
        CHECK(retired.Compare(second) == second.Compare(retired));
        // A changed active field still takes precedence over a retired ID.
        CHECK(first.Compare(retired) == NetworkSchemaDifference{NetworkSchemaMismatch::Field, 10, 1});
        schema.tombstonedFields = {TestSupport::FieldIdValue(41), TestSupport::FieldIdValue(90)};
        capture();
        CHECK(retired.Compare(wire.Build(adapters).Value()).kind == NetworkSchemaMismatch::None);
        wire.capture = ReplicationMetadataCapture::Build(wire.inventory, {}, {}).Value();
        REQUIRE(wire.Build().HasError());
    }

    TEST_CASE("Network role selection requires the same explicit transport policy as project preflight", "[network][target][schema]") {
        WireFixture wire;
        const auto schema = wire.Build().Value();
        Fixture fixture(schema.HandshakeFingerprint());
        auto settings = ParseNetworkProjectSettings(SerializeNetworkProjectSettings(fixture.project)).Value();
        settings.transport = {};
        fixture.project = NetworkProjectSettings::Create(settings).Value();
        REQUIRE(RequireCompleteNetworkReplicationInventory(fixture.project).HasValue());

        SECTION("A configured provider cannot supply missing project requirements") {
            REQUIRE(ValidateTransportCapabilities(fixture.host.providers[0].capabilities));
        }
        SECTION("An inert provider descriptor cannot authorize network traffic") {
            TransportCapabilities inert;
            inert.revision = 1;
            inert.delivery.fill(TransportSupport::Unsupported);
            REQUIRE(ValidateTransportCapabilities(inert));
            fixture.product.providers[0].capabilities = inert;
            fixture.inventory.providers[0].capabilities = inert;
            fixture.host.providers[0].capabilities = inert;
        }

        const auto &capabilities = fixture.host.providers[0].capabilities;
        for (const auto role : {NetworkProjectRole::Client, NetworkProjectRole::ListenServer, NetworkProjectRole::DedicatedServer}) {
            CAPTURE(role);
            fixture.selection.role = role;
            REQUIRE(PreflightNetworkProjectSettings(fixture.project, role, capabilities).HasError());
            const auto failure = fixture.Assess().diagnostic;
            CHECK(failure.capability == NetworkTargetCapabilityKind::Provider);
            CHECK(failure.reason == NetworkTargetFailureReason::ProjectUnavailable);
            CHECK(failure.remediation == NetworkTargetRemediation::ConfigureProject);
            CHECK(failure.role == role);
            CHECK(failure.provider == fixture.selection.provider);
            CHECK(schema.Manifest(wire.Candidate(fixture)).HasError());
        }

        fixture.selection.role = NetworkProjectRole::Standalone;
        fixture.selection.provider = {};
        fixture.selection.protocolVersion = {};
        fixture.requirements.requiredRoles = NetworkProjectRoleSet::Standalone;
        fixture.requirements.requiredProvider = {};
        CHECK(PreflightNetworkProjectSettings(fixture.project, fixture.selection.role, capabilities).HasValue());
        CHECK(fixture.Assess().Admitted());
    }

    TEST_CASE("A client transport contract must also fit its selected authority provider", "[network][schema]") {
        WireFixture wire;
        const auto schema = wire.Build().Value();
        Fixture client(schema.HandshakeFingerprint()), server(schema.HandshakeFingerprint());
        server.selection.role = NetworkProjectRole::ListenServer;
        auto policy = ParseNetworkProjectSettings(SerializeNetworkProjectSettings(client.project)).Value();
        policy.transport.capabilities.requiredChannels = 4;
        client.project = NetworkProjectSettings::Create(policy).Value();
        server.product.providers[0].capabilities.maximumChannels = 2;
        server.inventory.providers[0] = server.product.providers[0];
        server.host.providers[0].capabilities.maximumChannels = 2;
        const auto a = wire.Candidate(client), b = wire.Candidate(server);
        const auto left = schema.Manifest(a), right = schema.Manifest(b);
        REQUIRE(left.HasValue());
        REQUIRE(right.HasValue());
        CHECK(CompareNetworkSchemaManifests(schema, a, left.Value(), schema, b, right.Value()).Value().kind ==
              NetworkSchemaMismatch::Provider);
    }

    TEST_CASE("Wire schema sorts codecs and isolates protocol incompatibility from build identity", "[network][schema]") {
        WireFixture wire;
        const auto first = wire.Build().Value();
        std::ranges::reverse(wire.messages);
        std::ranges::reverse(wire.codecs);
        const auto second = wire.Build().Value();
        REQUIRE(first.Digest() == second.Digest());
        REQUIRE(first.Compare(second).kind == NetworkSchemaMismatch::None);
        std::uint64_t token{};
        for (auto byte : std::span{first.Digest().bytes}.first(8))
            token = token * 256 + byte;
        CHECK(token == first.HandshakeFingerprint());
        ++wire.codecs[1].maximumPayloadBytes;
        const auto changed = wire.Build().Value();
        CHECK(first.Compare(changed).kind == NetworkSchemaMismatch::Protocol);
        CHECK(first.HandshakeFingerprint() != changed.HandshakeFingerprint());
        wire.codecs[0] = wire.codecs[1];
        CHECK(wire.Build().HasError());
        wire = WireFixture{};
        wire.capture.reset();
        CHECK(wire.Build().HasError());
    }

    TEST_CASE("Promotion revalidates exact network artifacts without rebuilding or trusting supplied JSON", "[network][schema]") {
        WireFixture wire;
        const auto schema = wire.Build().Value();
        Fixture client(schema.HandshakeFingerprint()), server(schema.HandshakeFingerprint());
        server.product.build = server.inventory.build = server.selection.expectedBuild = NetworkProductBuildId::Create(200).Value();
        server.selection.role = NetworkProjectRole::DedicatedServer;
        auto a = wire.Candidate(client);
        auto b = wire.Candidate(server);
        b.candidate.bytes[0] = 3;
        b.archive.bytes[0] = 4;
        const auto left = schema.Manifest(a);
        const auto right = schema.Manifest(b);
        REQUIRE(left.HasValue());
        REQUIRE(right.HasValue());
        REQUIRE(left.Value() != right.Value());
        const auto compare = [&] {
            return CompareNetworkSchemaManifests(schema, a, left.Value(), schema, b, right.Value());
        };
        CHECK(compare().Value().kind == NetworkSchemaMismatch::None);
        CHECK(CompareNetworkSchemaManifests(schema, a, left.Value(), schema, a, left.Value()).Value().kind == NetworkSchemaMismatch::Role);
        CHECK(CompareNetworkSchemaManifests(schema, a, left.Value() + " ", schema, b, right.Value()).HasError());
        b.archive.bytes[0]++;
        CHECK(compare().HasError());
        b.archive.bytes[0]--;
        b.candidate.bytes[0]++;
        CHECK(compare().HasError());
        b.candidate.bytes[0]--;
        b.cookedReplication = {};
        CHECK(schema.Manifest(b).HasError());
        b.cookedReplication = wire.capture->Fingerprint();
        server.host.providers[0].installed = false;
        CHECK(schema.Manifest(b).HasError());
        server.host.providers[0].installed = true;
        REQUIRE(compare().HasValue());
        const auto legacy = TestSupport::LegacyNetworkSettingsDocument(client.project, TestSupport::LegacyNetworkSettingsVersion::Two);
        client.project = NetworkProjectSettings::Create(ParseNetworkProjectSettings(legacy.dump()).Value()).Value();
        CHECK(schema.Manifest(a).HasError());
    }

    TEST_CASE("A cooperative stream admits only qualified client protocols with owner-thread progress", "[network][target][cooperative]") {
        Fixture fixture;
        auto &provider = fixture.host.providers[0];
        provider.cooperativeStream =
            NetworkCooperativeStream{fixture.host.protocol.protocol, fixture.host.protocol.supportedVersions, true};
        REQUIRE(fixture.Assess().Admitted());
        auto &stream = *provider.cooperativeStream;
        auto expected = NetworkTargetFailureReason::HostUnsupported;
        auto subject = NetworkTargetCapabilityKind::Provider;
        SECTION("no owner pump") {
            stream.ownerPumpAvailable = false;
        }
        SECTION("listen authority cannot use a client stream") {
            fixture.selection.role = NetworkProjectRole::ListenServer;
        }
        SECTION("dedicated authority cannot use a client stream") {
            fixture.selection.role = NetworkProjectRole::DedicatedServer;
        }
        SECTION("provider supports a different wire family") {
            stream.protocol = ProtocolId::Create(99).Value();
            expected = NetworkTargetFailureReason::Incompatible;
            subject = NetworkTargetCapabilityKind::Protocol;
        }
        SECTION("host supports a version that this provider does not") {
            stream.versions = {{1, 1}, {1, 2}};
            expected = NetworkTargetFailureReason::Incompatible;
            subject = NetworkTargetCapabilityKind::Protocol;
        }
        SECTION("unqualified protocol range") {
            stream.versions = {};
            expected = NetworkTargetFailureReason::Invalid;
            subject = NetworkTargetCapabilityKind::Input;
        }
        const auto result = fixture.Assess();
        CHECK(result.diagnostic.reason == expected);
        CHECK(result.diagnostic.capability == subject);
        if (subject != NetworkTargetCapabilityKind::Input)
            CHECK(result.diagnostic.provider == fixture.selection.provider);
        provider.cooperativeStream.reset();
        CHECK(fixture.Assess().Admitted());
    }

    TEST_CASE("Mandatory server roles cannot depend on a client-only stream", "[network][target][cooperative]") {
        Fixture fixture;
        const auto alternative = NetworkTransportProviderId::Create(8).Value();
        fixture.product.providers[1] = fixture.product.providers[0];
        fixture.product.providers[1].id = alternative;
        fixture.inventory.providers[1] = fixture.product.providers[1];
        fixture.host.providers[1] = fixture.host.providers[0];
        fixture.host.providers[1].id = alternative;
        fixture.product.providerCount = fixture.inventory.providerCount = fixture.host.providerCount = 2;
        auto &provider = fixture.host.providers[0];
        provider.cooperativeStream =
            NetworkCooperativeStream{fixture.host.protocol.protocol, fixture.host.protocol.supportedVersions, true};
        REQUIRE(fixture.Assess().Admitted());

        auto expected = NetworkProjectRole::ListenServer;
        SECTION("listen server required alongside the selected client") {
            fixture.requirements.requiredRoles = NetworkProjectRoleSet::Client | NetworkProjectRoleSet::ListenServer;
        }
        SECTION("dedicated server required alongside the selected client") {
            fixture.requirements.requiredRoles = NetworkProjectRoleSet::Client | NetworkProjectRoleSet::DedicatedServer;
            expected = NetworkProjectRole::DedicatedServer;
        }
        SECTION("standalone selection preserves the first mandatory server conflict") {
            fixture.requirements.requiredRoles = NetworkProjectRoleSet::ListenServer | NetworkProjectRoleSet::DedicatedServer;
            fixture.selection.role = NetworkProjectRole::Standalone;
            fixture.selection.provider = {};
            fixture.selection.protocolVersion = {};
        }
        const auto failure = fixture.Assess().diagnostic;
        CHECK(failure.capability == NetworkTargetCapabilityKind::Provider);
        CHECK(failure.reason == NetworkTargetFailureReason::HostUnsupported);
        CHECK(failure.remediation == NetworkTargetRemediation::ChooseSupportedHost);
        CHECK(failure.role == expected);
        CHECK(failure.provider == provider.id);

        fixture.requirements.requiredProvider = {};
        CHECK(fixture.Assess().Admitted());
        fixture.requirements.requiredProvider = provider.id;
        provider.cooperativeStream.reset();
        CHECK(fixture.Assess().Admitted());
    }

    TEST_CASE("Cooperative streams reject unsupported delivery promises in package and host evidence", "[network][target][cooperative]") {
        Fixture fixture;
        auto &provider = fixture.host.providers[0];
        provider.cooperativeStream =
            NetworkCooperativeStream{fixture.host.protocol.protocol, fixture.host.protocol.supportedVersions, true};
        auto remediation = NetworkTargetRemediation::SelectAvailableCapability;
        SECTION("packaged provider advertises datagrams") {
            fixture.product.providers[0].capabilities.delivery[static_cast<std::size_t>(DeliveryPolicy::UnreliableUnordered)] =
                TransportSupport::Available;
            fixture.inventory.providers[0] = fixture.product.providers[0];
            remediation = NetworkTargetRemediation::RebuildPackage;
        }
        SECTION("installed provider advertises unordered messages") {
            provider.capabilities.delivery[static_cast<std::size_t>(DeliveryPolicy::ReliableUnordered)] = TransportSupport::Available;
        }
        SECTION("installed provider advertises per-message deadlines") {
            provider.capabilities.deadlines = TransportSupport::Available;
            provider.capabilities.maximumDeadlineMilliseconds = 10;
        }
        SECTION("ordered delivery unavailable") {
            provider.capabilities.delivery[static_cast<std::size_t>(DeliveryPolicy::ReliableOrdered)] = TransportSupport::Unavailable;
            provider.capabilities.maximumChannels = 0;
            provider.capabilities.maximumMessageBytes = 0;
        }
        const auto result = fixture.Assess();
        CHECK(result.diagnostic.reason == NetworkTargetFailureReason::Incompatible);
        CHECK(result.diagnostic.capability == NetworkTargetCapabilityKind::Provider);
        CHECK(result.diagnostic.remediation == remediation);
    }

    TEST_CASE("Automation checks cooperative stream readiness without changing the product manifest", "[network][target][cooperative]") {
        WireFixture wire;
        const auto schema = wire.Build().Value();
        Fixture fixture(schema.HandshakeFingerprint());
        const auto encoded = SerializeNetworkProductCapabilityManifest(fixture.product).Value();
        fixture.product = ParseNetworkProductCapabilityManifest(encoded).Value();
        auto &provider = fixture.host.providers[0];
        provider.cooperativeStream =
            NetworkCooperativeStream{fixture.host.protocol.protocol, fixture.host.protocol.supportedVersions, true};
        const auto candidate = wire.Candidate(fixture);
        REQUIRE(schema.Manifest(candidate).HasValue());
        provider.cooperativeStream->ownerPumpAvailable = false;
        REQUIRE(schema.Manifest(candidate).HasError());
        CHECK(SerializeNetworkProductCapabilityManifest(fixture.product).Value() == encoded);
    }

    TEST_CASE("Network target admits explicit client listen and dedicated roles without renderer tier", "[unit][network][target]") {
        Fixture fixture;
        for (const auto role : {NetworkProjectRole::Client, NetworkProjectRole::ListenServer, NetworkProjectRole::DedicatedServer}) {
            fixture.selection.role = role;
            const auto assessment = fixture.Assess();
            REQUIRE(assessment.Admitted());
            REQUIRE(assessment.matrix.roles[static_cast<std::size_t>(role)].packaged);
            REQUIRE(assessment.matrix.roles[static_cast<std::size_t>(role)].hostSupported);
            REQUIRE(assessment.matrix.roles[static_cast<std::size_t>(role)].selected);
            REQUIRE(assessment.matrix.providers[0].packaged);
            REQUIRE(assessment.matrix.providers[0].installed);
            REQUIRE(assessment.matrix.providers[0].hostSupported);
            REQUIRE(assessment.matrix.providers[0].configured);
            REQUIRE(assessment.matrix.providers[0].projectRequired);
            REQUIRE(assessment.matrix.providers[0].selected);
            REQUIRE(assessment.matrix.protocolPackaged);
            REQUIRE(assessment.matrix.protocolHostSupported);
            REQUIRE(assessment.matrix.protocolProjectRequired);
            REQUIRE(assessment.matrix.protocolSelected);
        }
        fixture.selection.role = NetworkProjectRole::Standalone;
        fixture.selection.provider = {};
        fixture.selection.protocolVersion = {};
        REQUIRE(fixture.Assess().Admitted());
    }

    TEST_CASE("Network role declarations require platform-qualified providers and matching host schemas", "[unit][network][target]") {
        using Platform = NetworkTargetPlatform;
        for (const auto platform : {Platform::Linux, Platform::MacOS, Platform::Windows, Platform::Android, Platform::IOS}) {
            for (const auto role : {NetworkProjectRole::Client, NetworkProjectRole::ListenServer, NetworkProjectRole::DedicatedServer}) {
                CAPTURE(platform, role);
                Fixture fixture;
                fixture.selection.role = role;
                fixture.product.platform = fixture.inventory.platform = fixture.host.platform = platform;
                const auto qualify = [&](const Platform supported) {
                    const auto mask = NetworkTargetPlatformMask{1} << static_cast<std::uint8_t>(supported);
                    fixture.product.providers[0].allowedPlatforms = mask;
                    fixture.inventory.providers[0].allowedPlatforms = mask;
                };
                qualify(platform == Platform::Linux ? Platform::Windows : Platform::Linux);
                const auto excluded = fixture.Assess();
                CHECK(excluded.diagnostic.capability == NetworkTargetCapabilityKind::Platform);
                CHECK(excluded.diagnostic.reason == NetworkTargetFailureReason::HostUnsupported);
                CHECK(excluded.diagnostic.platform == platform);
                CHECK(excluded.diagnostic.role == role);
                CHECK(excluded.diagnostic.provider == fixture.selection.provider);

                qualify(platform);
                REQUIRE(fixture.Assess().Admitted());
                ++fixture.host.protocol.schemaFingerprint;
                const auto incompatible = fixture.Assess();
                CHECK(incompatible.diagnostic.capability == NetworkTargetCapabilityKind::Protocol);
                CHECK(incompatible.diagnostic.reason == NetworkTargetFailureReason::Incompatible);
                CHECK(incompatible.diagnostic.role == role);
                CHECK(incompatible.matrix.protocolPackaged);
                CHECK_FALSE(incompatible.matrix.protocolHostSupported);
            }
        }
    }

    TEST_CASE("Standalone package requires neither runtime nor provider and cannot claim client", "[unit][network][target]") {
        Fixture fixture;
        fixture.product.supportedRoles = NetworkProjectRoleSet::Standalone;
        fixture.product.includesNetworkRuntime = false;
        fixture.product.protocol = {};
        fixture.product.providerCount = 0;
        fixture.inventory.supportedRoles = NetworkProjectRoleSet::Standalone;
        fixture.inventory.includesNetworkRuntime = false;
        fixture.inventory.protocol = {};
        fixture.inventory.providerCount = 0;
        fixture.host.supportedRoles = NetworkProjectRoleSet::Standalone;
        fixture.host.networkRuntimeInstalled = false;
        fixture.host.protocol = {};
        fixture.host.providerCount = 0;
        fixture.requirements.requiredRoles = NetworkProjectRoleSet::Standalone;
        fixture.requirements.requiredProvider = {};
        fixture.selection.role = NetworkProjectRole::Standalone;
        fixture.selection.provider = {};
        fixture.selection.protocolVersion = {};
        REQUIRE(fixture.Assess().Admitted());
        SECTION("Disabled network facts survive a manifest round trip") {
            const auto encoded = SerializeNetworkProductCapabilityManifest(fixture.product);
            REQUIRE(encoded.HasValue());
            const auto parsed = ParseNetworkProductCapabilityManifest(encoded.Value());
            REQUIRE(parsed.HasValue());
            fixture.product = parsed.Value();
            CHECK(fixture.product.protocol == NetworkProjectProtocolPolicy{});
            CHECK(fixture.Assess().Admitted());
            CHECK(SerializeNetworkProductCapabilityManifest(fixture.product).Value() == encoded.Value());
        }
        SECTION("A disabled manifest cannot discard stale protocol or schema facts") {
            for (const auto &protocol : {fixture.project.Protocol(), NetworkProjectProtocolPolicy{.schemaFingerprint = 1}}) {
                fixture.product.protocol = protocol;
                fixture.inventory.protocol = protocol;
                CHECK(fixture.Assess().diagnostic.reason == NetworkTargetFailureReason::Invalid);
                CHECK(SerializeNetworkProductCapabilityManifest(fixture.product).HasError());
            }
        }
        SECTION("An invalid nonempty protocol version is not absent") {
            fixture.selection.protocolVersion = {.major = 0, .minor = 1};
            CHECK(fixture.Assess().diagnostic.reason == NetworkTargetFailureReason::Invalid);
        }
        SECTION("A standalone-only product cannot select a client") {
            fixture.selection.role = NetworkProjectRole::Client;
            fixture.selection.provider = NetworkTransportProviderId::Create(7).Value();
            fixture.selection.protocolVersion = {.major = 1, .minor = 0};
            REQUIRE(fixture.Assess().diagnostic.reason == NetworkTargetFailureReason::NotPackaged);
        }
    }

    TEST_CASE("Network target reports missing project product and host roles", "[unit][network][target]") {
        Fixture fixture;
        fixture.product.supportedRoles =
            NetworkProjectRoleSet::Standalone | NetworkProjectRoleSet::ListenServer | NetworkProjectRoleSet::DedicatedServer;
        fixture.inventory.supportedRoles = fixture.product.supportedRoles;
        auto assessment = fixture.Assess();
        REQUIRE_FALSE(assessment.Admitted());
        REQUIRE(assessment.diagnostic.capability == NetworkTargetCapabilityKind::Role);
        REQUIRE(assessment.diagnostic.reason == NetworkTargetFailureReason::NotPackaged);
        REQUIRE(assessment.diagnostic.remediation == NetworkTargetRemediation::RebuildPackage);
        REQUIRE(assessment.diagnostic.role == NetworkProjectRole::Client);

        fixture = Fixture{};
        fixture.host.supportedRoles =
            NetworkProjectRoleSet::Standalone | NetworkProjectRoleSet::ListenServer | NetworkProjectRoleSet::DedicatedServer;
        assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.reason == NetworkTargetFailureReason::HostUnsupported);
        REQUIRE(assessment.diagnostic.role == NetworkProjectRole::Client);

        fixture = Fixture{};
        fixture.requirements.requiredRoles = static_cast<NetworkProjectRoleSet>(1U << 5U);
        assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.capability == NetworkTargetCapabilityKind::Input);
        REQUIRE(assessment.diagnostic.reason == NetworkTargetFailureReason::Invalid);
    }

    TEST_CASE("Network target rejects package role protocol and provider inventory mismatch", "[unit][network][target]") {
        Fixture fixture;
        fixture.inventory.supportedRoles = NetworkProjectRoleSet::Standalone;
        auto assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.capability == NetworkTargetCapabilityKind::Role);
        REQUIRE(assessment.diagnostic.reason == NetworkTargetFailureReason::PackageMismatch);
        REQUIRE(assessment.diagnostic.role == NetworkProjectRole::Client);

        fixture = Fixture{};
        fixture.inventory.protocol.schemaFingerprint = 10;
        assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.capability == NetworkTargetCapabilityKind::Protocol);
        REQUIRE(assessment.diagnostic.reason == NetworkTargetFailureReason::PackageMismatch);
        REQUIRE(assessment.diagnostic.protocol == fixture.project.Protocol().protocol);
        REQUIRE_FALSE(assessment.matrix.protocolPackaged);

        fixture = Fixture{};
        fixture.inventory.providerCount = 0;
        assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.reason == NetworkTargetFailureReason::PackageMismatch);
        REQUIRE(assessment.diagnostic.provider == fixture.selection.provider);
        REQUIRE(assessment.diagnostic.remediation == NetworkTargetRemediation::RebuildPackage);

        fixture = Fixture{};
        fixture.inventory.providers[0].capabilities.maximumChannels = 3;
        assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.capability == NetworkTargetCapabilityKind::Provider);
        REQUIRE(assessment.diagnostic.reason == NetworkTargetFailureReason::PackageMismatch);
        REQUIRE(assessment.diagnostic.provider == fixture.selection.provider);
    }

    TEST_CASE("Network target reports installed supported configured and runtime host states", "[unit][network][target]") {
        Fixture fixture;
        fixture.host.providers[0].installed = false;
        fixture.host.providers[0].hostSupported = false;
        fixture.host.providers[0].configured = false;
        auto assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.reason == NetworkTargetFailureReason::NotInstalled);
        REQUIRE(assessment.diagnostic.provider == fixture.selection.provider);
        REQUIRE(assessment.diagnostic.remediation == NetworkTargetRemediation::InstallTarget);

        fixture = Fixture{};
        fixture.host.providers[0].hostSupported = false;
        assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.reason == NetworkTargetFailureReason::HostUnsupported);
        REQUIRE(assessment.diagnostic.remediation == NetworkTargetRemediation::ChooseSupportedHost);

        fixture = Fixture{};
        fixture.host.providers[0].configured = false;
        assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.reason == NetworkTargetFailureReason::ProjectUnavailable);
        REQUIRE(assessment.diagnostic.remediation == NetworkTargetRemediation::ConfigureProject);

        fixture = Fixture{};
        fixture.host.networkRuntimeInstalled = false;
        assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.capability == NetworkTargetCapabilityKind::NetworkRuntime);
        REQUIRE(assessment.diagnostic.reason == NetworkTargetFailureReason::NotInstalled);
    }

    TEST_CASE("Network target requires exact packaged and selected provider", "[unit][network][target]") {
        Fixture fixture;
        fixture.requirements.requiredProvider = NetworkTransportProviderId::Create(8).Value();
        auto assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.reason == NetworkTargetFailureReason::NotPackaged);
        REQUIRE(assessment.diagnostic.provider == fixture.requirements.requiredProvider);

        fixture.product.providerCount = 2;
        fixture.product.providers[1] = fixture.product.providers[0];
        fixture.product.providers[1].id = fixture.requirements.requiredProvider;
        fixture.inventory.providerCount = 2;
        fixture.inventory.providers[1] = fixture.product.providers[1];
        fixture.host.providerCount = 2;
        fixture.host.providers[1] = fixture.host.providers[0];
        fixture.host.providers[1].id = fixture.requirements.requiredProvider;
        assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.reason == NetworkTargetFailureReason::NotSelected);
        REQUIRE(assessment.diagnostic.provider == fixture.requirements.requiredProvider);
    }

    TEST_CASE("Network target rejects platform protocol and transport mismatch without fallback", "[unit][network][target]") {
        Fixture fixture;
        fixture.host.platform = NetworkTargetPlatform::Windows;
        auto assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.capability == NetworkTargetCapabilityKind::Platform);
        REQUIRE(assessment.diagnostic.platform == NetworkTargetPlatform::Linux);

        fixture = Fixture{};
        fixture.product.providers[0].allowedPlatforms = std::uint32_t{1} << static_cast<std::uint8_t>(NetworkTargetPlatform::Windows);
        fixture.inventory.providers[0].allowedPlatforms = fixture.product.providers[0].allowedPlatforms;
        assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.capability == NetworkTargetCapabilityKind::Platform);
        REQUIRE(assessment.diagnostic.provider == fixture.selection.provider);

        fixture = Fixture{};
        fixture.host.protocol.schemaFingerprint = 2;
        assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.capability == NetworkTargetCapabilityKind::Protocol);
        REQUIRE(assessment.diagnostic.protocol == fixture.project.Protocol().protocol);
        REQUIRE(assessment.diagnostic.remediation == NetworkTargetRemediation::UpgradeProtocol);

        fixture = Fixture{};
        fixture.host.providers[0].capabilities.maximumChannels = 1;
        assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.capability == NetworkTargetCapabilityKind::Provider);
        REQUIRE(assessment.diagnostic.reason == NetworkTargetFailureReason::Incompatible);
        REQUIRE(assessment.diagnostic.remediation == NetworkTargetRemediation::SelectAvailableCapability);

        fixture = Fixture{};
        fixture.inventory.providers[0].id = NetworkTransportProviderId::Create(9).Value();
        assessment = fixture.Assess();
        REQUIRE(assessment.diagnostic.reason == NetworkTargetFailureReason::PackageMismatch);
    }

    TEST_CASE("Network target fences stale replacement cancellation and shutdown", "[unit][network][target]") {
        Fixture fixture;
        fixture.selection.expectedBuild = NetworkProductBuildId::Create(99).Value();
        REQUIRE(fixture.Assess().diagnostic.reason == NetworkTargetFailureReason::Stale);
        fixture = Fixture{};
        fixture.selection.expectedHostRevision = NetworkHostCapabilityRevision::Create(1).Value();
        REQUIRE(fixture.Assess().diagnostic.reason == NetworkTargetFailureReason::Stale);
        fixture = Fixture{};
        fixture.selection.lifecycle = NetworkTargetLifecycle::Cancelling;
        REQUIRE(fixture.Assess().diagnostic.reason == NetworkTargetFailureReason::Cancelled);
        fixture.selection.lifecycle = NetworkTargetLifecycle::ShuttingDown;
        REQUIRE(fixture.Assess().diagnostic.reason == NetworkTargetFailureReason::ShuttingDown);
        fixture = Fixture{};
        fixture.product.profileRevision = NetworkProjectProfileRevision::Create(2).Value();
        REQUIRE(fixture.Assess().diagnostic.capability == NetworkTargetCapabilityKind::ProjectProfile);
    }

    TEST_CASE("Legacy product provider order parses and canonicalizes by identity without changing selection", "[unit][network][target]") {
        Fixture fixture;
        const auto encoded = SerializeNetworkProductCapabilityManifest(fixture.product);
        REQUIRE(encoded.HasValue());
        auto legacy = nlohmann::json::parse(encoded.Value());
        auto &providers = legacy.at("providers");
        const auto first = providers.at(0).at("id").get<std::uint64_t>();
        auto other = providers.at(0);
        other["id"] = first + 1;
        providers.insert(providers.begin(), other);
        const auto migrated = ParseNetworkProductCapabilityManifest(legacy.dump());
        REQUIRE(migrated.HasValue());
        const auto canonical = SerializeNetworkProductCapabilityManifest(migrated.Value());
        REQUIRE(canonical.HasValue());
        auto expected = legacy;
        std::swap(expected["providers"][0], expected["providers"][1]);
        CHECK(canonical.Value() == expected.dump());
        CHECK(migrated.Value().providers.front().id.Value() == first + 1);
    }

    TEST_CASE("Product manifest is closed bounded and deterministic for packaging automation", "[unit][network][target]") {
        Fixture fixture;
        const auto encoded = SerializeNetworkProductCapabilityManifest(fixture.product);
        REQUIRE(encoded.HasValue());
        const auto parsed = ParseNetworkProductCapabilityManifest(encoded.Value());
        REQUIRE(parsed.HasValue());
        REQUIRE(SerializeNetworkProductCapabilityManifest(parsed.Value()).Value() == encoded.Value());
        REQUIRE(
            AssessNetworkTarget(fixture.project, parsed.Value(), fixture.inventory, fixture.host, fixture.requirements, fixture.selection)
                .Admitted());
        auto document = nlohmann::json::parse(encoded.Value());
        document["credentialReference"] = "secret";
        const auto rejectedSecret = ParseNetworkProductCapabilityManifest(document.dump());
        REQUIRE(rejectedSecret.HasError());
        REQUIRE(rejectedSecret.ErrorValue().code.Value() == "network.target_manifest.invalid");
        document = nlohmann::json::parse(encoded.Value());
        document["contractVersion"] = 2;
        REQUIRE(ParseNetworkProductCapabilityManifest(document.dump()).HasError());
        REQUIRE(ParseNetworkProductCapabilityManifest("{\"build\":1,\"build\":2}").HasError());
        const auto oversized = ParseNetworkProductCapabilityManifest(std::string(16 * 1024 + 1, 'x'));
        REQUIRE(oversized.HasError());
        REQUIRE(oversized.ErrorValue().code.Value() == "network.target_manifest.capacity_exceeded");
        document = nlohmann::json::parse(encoded.Value());
        document["providers"][0]["id"] = document["providers"][0]["id"].get<std::uint64_t>() + 1;
        REQUIRE(ParseNetworkProductCapabilityManifest(document.dump()).HasValue());
    }

    TEST_CASE("Migrated project settings still require the exact packaged target", "[unit][network][target]") {
        Fixture fixture;
        const auto legacy = TestSupport::LegacyNetworkSettingsDocument(fixture.project, TestSupport::LegacyNetworkSettingsVersion::One);
        const auto migrated = ParseNetworkProjectSettings(legacy.dump());
        REQUIRE(migrated.HasValue());
        REQUIRE(migrated.Value().replication.completeness == NetworkReplicationInventoryCompleteness::Unknown);
        const auto migratedProject = NetworkProjectSettings::Create(migrated.Value());
        REQUIRE(migratedProject.HasValue());
        REQUIRE(AssessNetworkTarget(migratedProject.Value(), fixture.product, fixture.inventory, fixture.host, fixture.requirements,
                                    fixture.selection)
                    .Admitted());
        fixture.host.providers[0].cooperativeStream =
            NetworkCooperativeStream{fixture.host.protocol.protocol, fixture.host.protocol.supportedVersions, false};
        CHECK(AssessNetworkTarget(migratedProject.Value(), fixture.product, fixture.inventory, fixture.host, fixture.requirements,
                                  fixture.selection)
                  .diagnostic.reason == NetworkTargetFailureReason::HostUnsupported);
        fixture.host.providers[0].cooperativeStream->ownerPumpAvailable = true;
        CHECK(AssessNetworkTarget(migratedProject.Value(), fixture.product, fixture.inventory, fixture.host, fixture.requirements,
                                  fixture.selection)
                  .Admitted());
        fixture.inventory.providerCount = 0;
        REQUIRE(AssessNetworkTarget(migratedProject.Value(), fixture.product, fixture.inventory, fixture.host, fixture.requirements,
                                    fixture.selection)
                    .diagnostic.reason == NetworkTargetFailureReason::PackageMismatch);
    }
}  // namespace
