#include "Horo/Application/NetworkSchemaRelease.h"
#include "NetworkProjectSettingsTestSupport.h"
#include "NetworkSchemaTestSupport.h"
#include "ReplicationDescriptorTestSupport.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <utility>

namespace Horo::Application {
    namespace {
        using namespace Network;
        using namespace Release;
        using Network::TestSupport::Manifest::Fixture;
        using Network::TestSupport::Manifest::WireFixture;
        using Network::TestSupport::RequireError;

        /** @brief Build one exact registered field so a cross-profile mismatch can identify its source. */
        NetworkWireSchema FieldSchema(WireFixture &wire, ReplicationCondition condition) {
            auto schema = Network::TestSupport::Schema();
            schema.fields.front().condition = condition;
            wire.inventory.declarations = {{schema}};
            wire.capture = ReplicationMetadataCapture::Build(wire.inventory, std::array{schema}, std::array{schema.owner}).Value();
            const std::array adapters{ReplicationSerializerDescriptor{.valueType = schema.fields.front().valueType,
                                                                      .codec = schema.fields.front().codec,
                                                                      .owner = schema.owner,
                                                                      .valueKind = ReplicationValueKind::SignedInteger,
                                                                      .quantization = {},
                                                                      .maximumEncodedBytes = 8,
                                                                      .maximumElementCount = 1}};
            return wire.Build(adapters).Value();
        }

        /** @brief Independent client and server packages share wire declarations but no release or target identity. */
        struct Package final {
            WireFixture wire;
            NetworkWireSchema schema;
            Fixture target;
            ReleaseArtifactManifestData data;

            explicit Package(NetworkProjectRole role, ReplicationCondition condition = ReplicationCondition::Always)
                : schema(FieldSchema(wire, condition)), target(schema.HandshakeFingerprint()) {
                const bool client = role == NetworkProjectRole::Client;
                const bool dedicated = role == NetworkProjectRole::DedicatedServer;
                auto settings = ParseNetworkProjectSettings(SerializeNetworkProjectSettings(target.project)).Value();
                settings.replication = wire.inventory;
                settings.profile.id = NetworkProjectProfileId::Create(client ? 17 : 23).Value();
                target.project = NetworkProjectSettings::Create(settings).Value();
                target.product.profile = settings.profile.id;
                target.product.build = target.inventory.build = target.selection.expectedBuild =
                    NetworkProductBuildId::Create(client ? 100 : 200).Value();
                target.selection.role = role;
                if (!client)
                    target.requirements.requiredRoles =
                        dedicated ? NetworkProjectRoleSet::DedicatedServer : NetworkProjectRoleSet::ListenServer;
                data.candidate = {client ? 42U : 43U};
                data.product.kind = dedicated ? DistributionProductKind::GameDedicatedServer : DistributionProductKind::GameRuntime;
                data.version = GameProductVersion{{1, 2, 3, {}, {}}};
                data.sourceRevision = {"abc123"};
                data.build = {client ? "build_client" : "build_server"};
                data.toolchainId = "clang_20";
                data.frozen.profile.bytes[0] = client ? 1 : 2;
                data.runtimeFeatures = {"network", "audio"};
                data.artifacts = {{"bin/game", ReleaseArtifactRole::Binary, 12, Sha256Digest{{3}}},
                                  {"assets.horo", ReleaseArtifactRole::AssetArchive, 28, Sha256Digest{{4}}}};
                data.extensions = {{"example.audit", 1, "{}"}};
            }

            NetworkSchemaReleaseInput Input() const {
                return {schema,      target.project,      target.product,   target.inventory,
                        target.host, target.requirements, target.selection, wire.capture->Fingerprint(),
                        data.build};
            }

            /** @brief Exercise canonical release serialization before promotion sees the immutable artifact. */
            ReleaseArtifactManifest Freeze() const {
                auto document = data;
                const auto extension = NetworkSchemaReleaseMetadata(Input(), document);
                REQUIRE(extension.HasValue());
                REQUIRE(extension.Value().name == "horo.network.schema");
                REQUIRE(extension.Value().version == 1);
                document.extensions.push_back(extension.Value());
                const auto final = ReleaseArtifactManifest::Create(std::move(document));
                REQUIRE(final.HasValue());
                auto parsed = ReleaseArtifactManifest::ParseCanonical(final.Value().CanonicalJson());
                REQUIRE(parsed.HasValue());
                REQUIRE(parsed.Value().Digest() == final.Value().Digest());
                return std::move(parsed).Value();
            }
        };

        TEST_CASE("Release schema evidence survives canonical packaging across compatible profiles", "[network][schema][release]") {
            Package client(NetworkProjectRole::Client);
            const auto left = client.Freeze();
            const auto base = ReleaseArtifactManifest::Create(client.data);
            REQUIRE(base.HasValue());
            auto expected = client.wire.Candidate(client.target);
            expected.candidate = base.Value().Digest();
            expected.archive = client.data.artifacts.back().digest;
            const auto evidence = client.schema.Manifest(expected);
            REQUIRE(evidence.HasValue());
            CHECK(left.Data().extensions.back().canonicalJson == evidence.Value());
            std::ranges::reverse(client.data.artifacts);
            std::ranges::reverse(client.data.runtimeFeatures);
            CHECK(client.Freeze().CanonicalJson() == left.CanonicalJson());
            for (const auto role : {NetworkProjectRole::ListenServer, NetworkProjectRole::DedicatedServer}) {
                Package server(role);
                const auto right = server.Freeze();
                REQUIRE(left.Digest() != right.Digest());
                const auto comparison = CompareNetworkSchemaReleases(client.Input(), left, server.Input(), right);
                REQUIRE(comparison.HasValue());
                CHECK(comparison.Value().kind == NetworkSchemaMismatch::None);

                auto stale = client.Input();
                ++stale.cookedReplication.bytes[0];
                RequireError(CompareNetworkSchemaReleases(stale, left, server.Input(), right), NetworkErrors::NetworkTargetManifestInvalid);
                server.target.host.providers[0].installed = false;
                RequireError(CompareNetworkSchemaReleases(client.Input(), left, server.Input(), right),
                             NetworkErrors::NetworkTargetManifestInvalid);
            }
            const auto twoClients = CompareNetworkSchemaReleases(client.Input(), left, client.Input(), left);
            REQUIRE(twoClients.HasValue());
            CHECK(twoClients.Value().kind == NetworkSchemaMismatch::Role);
        }

        TEST_CASE("Promotion rejects changed release bytes even when the outer manifest remains canonical", "[network][schema][release]") {
            const Package client(NetworkProjectRole::Client);
            const Package server(NetworkProjectRole::DedicatedServer);
            const auto left = client.Freeze();
            const auto right = server.Freeze();
            auto changed = right.Data();
            REQUIRE(changed.extensions.back().name == "horo.network.schema");
            REQUIRE(changed.artifacts.front().role == ReleaseArtifactRole::AssetArchive);
            SECTION("missing extension") {
                changed.extensions.pop_back();
            }
            SECTION("unsupported extension version") {
                ++changed.extensions.back().version;
            }
            SECTION("substituted extension") {
                changed.extensions.back() = left.Data().extensions.back();
            }
            SECTION("tampered extension") {
                changed.extensions.back().canonicalJson = "{}";
            }
            SECTION("other extension changed") {
                changed.extensions.front().canonicalJson = "[]";
            }
            SECTION("new candidate identity") {
                ++changed.candidate.value;
            }
            SECTION("different release build") {
                changed.build.value += "_new";
            }
            SECTION("different frozen profile") {
                ++changed.frozen.profile.bytes[0];
            }
            SECTION("recooked archive") {
                ++changed.artifacts.front().digest.bytes[0];
            }
            SECTION("replaced binary") {
                ++changed.artifacts.back().digest.bytes[0];
            }
            const auto candidate = ReleaseArtifactManifest::Create(std::move(changed));
            REQUIRE(candidate.HasValue());
            RequireError(CompareNetworkSchemaReleases(client.Input(), left, server.Input(), candidate.Value()),
                         NetworkErrors::NetworkTargetManifestInvalid);
        }

        TEST_CASE("Release schema assembly rejects unsupported roles and incomplete cook evidence", "[network][schema][release]") {
            Package client(NetworkProjectRole::Client);
            auto input = client.Input();
            auto data = client.data;
            SECTION("no archive") {
                data.artifacts.pop_back();
            }
            SECTION("zero archive size") {
                data.artifacts.back().size = 0;
            }
            SECTION("zero archive digest") {
                data.artifacts.back().digest = {};
            }
            SECTION("ambiguous archives") {
                data.artifacts.push_back({"other.horo", ReleaseArtifactRole::AssetArchive, 11, Sha256Digest{{5}}});
            }
            SECTION("already stamped") {
                data = client.Freeze().Data();
            }
            SECTION("foreign component") {
                data.product.componentId = "renderer";
            }
            SECTION("wrong version family") {
                data.version = EngineProductVersion{{1, 2, 3, {}, {}}};
            }
            SECTION("dedicated package on client") {
                data.product.kind = DistributionProductKind::GameDedicatedServer;
            }
            SECTION("wrong platform") {
                data.platform = DistributionPlatform::MacOS;
            }
            SECTION("stale build") {
                input.build.value += "_old";
            }
            SECTION("stale cook metadata") {
                ++input.cookedReplication.bytes[0];
            }
            SECTION("missing host capability") {
                client.target.host.providers[0].installed = false;
            }
            SECTION("migrated project lacks an authored inventory") {
                const auto legacy =
                    Network::TestSupport::LegacyNetworkSettingsDocument(client.target.project,
                                                                        Network::TestSupport::LegacyNetworkSettingsVersion::Two);
                client.target.project = NetworkProjectSettings::Create(ParseNetworkProjectSettings(legacy.dump()).Value()).Value();
                REQUIRE(client.target.project.ReplicationInventory().completeness == NetworkReplicationInventoryCompleteness::Unknown);
            }
            RequireError(NetworkSchemaReleaseMetadata(input, data), NetworkErrors::NetworkTargetManifestInvalid);
        }

        TEST_CASE("Individually valid network packages retain actionable peer mismatch identities", "[network][schema][release]") {
            Package client(NetworkProjectRole::Client);
            Package server(NetworkProjectRole::DedicatedServer);
            NetworkSchemaDifference expected{};
            SECTION("field condition") {
                server = Package(NetworkProjectRole::DedicatedServer, ReplicationCondition::OwnerOnly);
                expected = {NetworkSchemaMismatch::Field, 10, 1};
            }
            SECTION("protocol declaration") {
                ++server.wire.codecs.front().maximumPayloadBytes;
                server.schema = FieldSchema(server.wire, ReplicationCondition::Always);
                auto policy = ParseNetworkProjectSettings(SerializeNetworkProjectSettings(server.target.project)).Value();
                policy.protocol.schemaFingerprint = server.schema.HandshakeFingerprint();
                server.target.project = NetworkProjectSettings::Create(policy).Value();
                server.target.product.protocol = server.target.inventory.protocol = server.target.host.protocol = policy.protocol;
                expected.kind = NetworkSchemaMismatch::Protocol;
            }
            SECTION("provider cannot meet the peer profile") {
                auto policy = ParseNetworkProjectSettings(SerializeNetworkProjectSettings(client.target.project)).Value();
                policy.transport.capabilities.requiredChannels = 4;
                client.target.project = NetworkProjectSettings::Create(policy).Value();
                server.target.product.providers[0].capabilities.maximumChannels = 2;
                server.target.inventory.providers[0] = server.target.product.providers[0];
                server.target.host.providers[0].capabilities.maximumChannels = 2;
                expected.kind = NetworkSchemaMismatch::Provider;
            }
            const auto left = client.Freeze();
            const auto right = server.Freeze();
            const auto difference = CompareNetworkSchemaReleases(client.Input(), left, server.Input(), right);
            REQUIRE(difference.HasValue());
            CHECK(difference.Value() == expected);
        }
    }  // namespace
}  // namespace Horo::Application
