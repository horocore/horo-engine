#pragma once
#include "Horo/Network/NetworkSchemaManifest.h"
#include "NetworkTestUtils.h"

namespace Horo::Network::TestSupport::Manifest {
    inline NetworkProjectSettings MakeProject(std::uint64_t token = 0) {
        auto input = DefaultNetworkProjectSettings(NetworkProjectSettingsId::Create(10).Value()).Value();
        if (token) {
            input.protocol.schemaFingerprint = token;
            input.replication.completeness = NetworkReplicationInventoryCompleteness::Complete;
        }
        input.supportedRoles = NetworkProjectRoleSet::Standalone | NetworkProjectRoleSet::Client | NetworkProjectRoleSet::ListenServer |
                               NetworkProjectRoleSet::DedicatedServer;
        input.transport.requirement = NetworkProjectTransportRequirement::Required;
        input.transport.capabilities.requiredDelivery[static_cast<std::size_t>(DeliveryPolicy::ReliableOrdered)] = true;
        input.transport.capabilities.requiredChannels = 2;
        input.transport.capabilities.requiredMaximumMessageBytes = 1024;
        return NetworkProjectSettings::Create(input).Value();
    }

    inline TransportCapabilities Capabilities() {
        TransportCapabilities capabilities;
        capabilities.revision = 1;
        capabilities.delivery[static_cast<std::size_t>(DeliveryPolicy::ReliableOrdered)] = TransportSupport::Available;
        capabilities.maximumChannels = 4;
        capabilities.maximumMessageBytes = 4096;
        return capabilities;
    }

    struct Fixture final {
        NetworkProjectSettings project;
        NetworkProductCapabilityManifest product{};
        NetworkTargetPackageInventory inventory{};
        NetworkTargetHostFacts host{};
        NetworkTargetRequirements requirements{};
        NetworkTargetSelection selection{};

        explicit Fixture(std::uint64_t token = 0) : project(MakeProject(token)) {
            const auto provider = NetworkTransportProviderId::Create(7).Value();
            product.build = NetworkProductBuildId::Create(100).Value();
            product.revision = NetworkProductCapabilityRevision::Create(1).Value();
            product.platform = NetworkTargetPlatform::Linux;
            product.supportedRoles = project.SupportedRoles();
            product.includesNetworkRuntime = true;
            product.profile = project.Profile().id;
            product.profileRevision = project.Profile().revision;
            product.protocol = project.Protocol();
            product.providerCount = 1;
            product.providers[0] = {provider, std::uint32_t{1} << static_cast<std::uint8_t>(NetworkTargetPlatform::Linux), Capabilities()};
            inventory.build = product.build;
            inventory.platform = product.platform;
            inventory.supportedRoles = product.supportedRoles;
            inventory.includesNetworkRuntime = true;
            inventory.protocol = product.protocol;
            inventory.providerCount = 1;
            inventory.providers[0] = product.providers[0];
            host.revision = NetworkHostCapabilityRevision::Create(2).Value();
            host.platform = product.platform;
            host.supportedRoles = product.supportedRoles;
            host.networkRuntimeInstalled = true;
            host.protocol = product.protocol;
            host.providerCount = 1;
            host.providers[0] = {provider, true, true, true, Capabilities()};
            requirements.requiredRoles = NetworkProjectRoleSet::Client;
            requirements.requiredProvider = provider;
            selection.role = NetworkProjectRole::Client;
            selection.provider = provider;
            selection.protocolVersion = {.major = 1, .minor = 0};
            selection.expectedBuild = product.build;
            selection.expectedProductRevision = product.revision;
            selection.expectedHostRevision = host.revision;
            selection.expectedProjectRevision = project.Revision();
        }

        NetworkTargetAssessment Assess() const {
            return AssessNetworkTarget(project, product, inventory, host, requirements, selection);
        }
    };

    /** @brief Two codecs for a single wire family. Metadata is borrowed only while building a snapshot. */
    struct WireFixture final {
        NetworkProjectProtocolPolicy policy = MakeProject().Protocol();
        std::array<ProtocolIdentityDescriptor, 1> families{{{policy.protocol, policy.supportedVersions}}};
        std::array<MessageIdentityDescriptor, 2> messages{
            {{policy.protocol, TestSupport::WireIdentity<MessageTypeId>(1), TestSupport::WireIdentity<MessageSchemaId>(11), {1, 0}, false},
             {policy.protocol, TestSupport::WireIdentity<MessageTypeId>(2), TestSupport::WireIdentity<MessageSchemaId>(12), {1, 0}, true}}};
        std::array<MessageCodecDescriptor, 2> codecs{{{policy.protocol, messages[0].id, messages[0].schema, {{1, 0}, {1, 0}}, 128},
                                                      {policy.protocol, messages[1].id, messages[1].schema, {{1, 0}, {1, 0}}, 256}}};
        NetworkReplicationInventory inventory{NetworkReplicationInventoryCompleteness::Complete, {}};
        ReplicationMetadataCapturePtr capture = ReplicationMetadataCapture::Build(inventory, {}, {}).Value();

        auto Build(std::span<const ReplicationSerializerDescriptor> serializers = {}, RpcDescriptorSnapshotPtr rpc = {}) const {
            return NetworkWireSchema::Build({{families, messages, {}, {}}, {codecs, {}}, capture, rpc, serializers});
        }

        NetworkSchemaCandidate Candidate(const Fixture &fixture) const {
            return {fixture.project,   fixture.product,         fixture.inventory,       fixture.host,          fixture.requirements,
                    fixture.selection, Horo::Sha256Digest{{1}}, Horo::Sha256Digest{{2}}, capture->Fingerprint()};
        }
    };

}  // namespace Horo::Network::TestSupport::Manifest
