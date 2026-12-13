#pragma once
/** @file NetworkSchemaManifest.h
 * @brief Offline peer compatibility and candidate-bound evidence for networked packages.
 */

#include "Horo/Network/MessageCodecRegistry.h"
#include "Horo/Network/NetworkTargetCapabilities.h"
#include "Horo/Network/ReplicationMetadataCapture.h"
#include "Horo/Network/RpcDescriptorRegistry.h"

namespace Horo::Network {
    /** @brief One protocol family and its exact canonical wire declarations. Spans are borrowed only during construction. */
    struct NetworkSchemaDeclarations final {
        ProtocolIdentityContributions protocol;
        MessageCodecContributions messages;
        ReplicationMetadataCapturePtr replication;
        RpcDescriptorSnapshotPtr rpcs;
        std::span<const ReplicationSerializerDescriptor> serializers;
        std::span<const ProtocolFeatureId> requiredFeatures{}; /**< Contract features that cannot be negotiated away. */
    };

    /** @brief First different declaration in a stable comparison order. */
    enum class NetworkSchemaMismatch : std::uint8_t {
        None,
        Protocol,
        Replication,
        Field,
        Rpc,
        Parameter,
        Serializer,
        Provider,
        Role,
        Version
    };

    /** @brief Redacted mismatch. Zero means no applicable stable identity. */
    struct NetworkSchemaDifference final {
        NetworkSchemaMismatch kind{};
        std::uint64_t declaration{}; /**< Schema or RPC identity. */
        std::uint64_t member{};      /**< Field or parameter identity. */
        bool operator==(const NetworkSchemaDifference &) const = default;
    };

    /** @brief Frozen release inputs for a single verified target. No credentials, native adapters or file paths. */
    struct NetworkSchemaCandidate final {
        const NetworkProjectSettings &project;
        const NetworkProductCapabilityManifest &product;
        const NetworkTargetPackageInventory &inventory;
        const NetworkTargetHostFacts &host;
        NetworkTargetRequirements requirements;
        NetworkTargetSelection selection;
        Sha256Digest candidate;         /**< Frozen candidate provenance before final manifest emission. */
        Sha256Digest archive;           /**< Exact cooked artifact digest. */
        Sha256Digest cookedReplication; /**< ReplicationMetadataCapture fingerprint pinned by the cook. */
    };

    /** @brief An immutable contract for a single protocol. Exact peer matching is stricter than descriptor migration. */
    class NetworkWireSchema final {
    public:
        /** @brief Validate one complete declaration set without loading adapters.
         * @param input Exact single-family inventory and approved cook metadata.
         * @return Canonical schema or typed declaration error. */
        [[nodiscard]] static Result<NetworkWireSchema> Build(const NetworkSchemaDeclarations &input);

        /** @brief Full SHA-256 used for candidate comparison. @return Canonical wire identity. */
        [[nodiscard]] const Sha256Digest &Digest() const noexcept {
            return digest_;
        }

        /** @brief Existing protocol policy and handshake carry the first eight digest bytes in network order.
         * @return Nonzero compatibility token. This does not replace full manifest checks at publication. */
        [[nodiscard]] std::uint64_t HandshakeFingerprint() const noexcept;

        /** @brief Compare immutable schema pins without exposing canonical defaults.
         * @param peer Other endpoint.
         * @return First mismatch with stable IDs, or None. */
        [[nodiscard]] NetworkSchemaDifference Compare(const NetworkWireSchema &peer) const noexcept;

        /** @brief Check a target against exact cook, product, inventory, role, protocol and RPC delivery evidence.
         * @param input Frozen release inputs. The host supplies candidate and archive digests.
         * @return Compact canonical JSON for the version-one horo.network.schema release extension. */
        [[nodiscard]] Result<std::string> Manifest(const NetworkSchemaCandidate &input) const;

    private:
        // Pair admission inspects the frozen RPC delivery declarations without exposing the snapshot.
        friend Result<NetworkSchemaDifference> CompareNetworkSchemaManifests(const NetworkWireSchema &, const NetworkSchemaCandidate &,
                                                                             std::string_view, const NetworkWireSchema &,
                                                                             const NetworkSchemaCandidate &, std::string_view);

        NetworkWireSchema() = default;
        ProtocolIdentityDescriptor protocol_;
        ProtocolVersion minimumRequired_{};
        ReplicationMetadataCapturePtr replication_;
        RpcDescriptorSnapshotPtr rpcs_;
        Sha256Digest protocolDigest_;
        Sha256Digest serializerDigest_;
        Sha256Digest digest_;
    };

    /** @brief Verify a pair of existing manifests against frozen inputs without performing a build.
     * Each RPC requires a common delivery mode across both selected packages and installations.
     * @param client Client contract.
     * @param clientTarget Exact client package.
     * @param clientManifest Canonical bytes retained at candidate assembly.
     * @param server Listen or dedicated authority contract.
     * @param serverTarget Exact authority package.
     * @param serverManifest Canonical bytes retained at candidate assembly.
     * @return Typed input rejection or first compatibility mismatch. Only None admits the pair. */
    [[nodiscard]] Result<NetworkSchemaDifference> CompareNetworkSchemaManifests(
        const NetworkWireSchema &client, const NetworkSchemaCandidate &clientTarget, std::string_view clientManifest,
        const NetworkWireSchema &server, const NetworkSchemaCandidate &serverTarget, std::string_view serverManifest);
}  // namespace Horo::Network
