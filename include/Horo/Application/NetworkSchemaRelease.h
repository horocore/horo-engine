#pragma once

/**
 * @file NetworkSchemaRelease.h
 * @brief Opt-in binding of network compatibility evidence to game release artifacts.
 */

#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Network/NetworkSchemaManifest.h"
#include "Horo/Release/ReleaseCandidateVerification.h"

namespace Horo::Application {
    /** @brief Trusted inputs for one product. Borrowed objects must remain unchanged throughout the call. */
    struct NetworkSchemaReleaseInput final {
        const Network::NetworkWireSchema &schema;
        const Network::NetworkProjectSettings &project;
        const Network::NetworkProductCapabilityManifest &product;
        const Network::NetworkTargetPackageInventory &inventory;
        const Network::NetworkTargetHostFacts &host;
        Network::NetworkTargetRequirements requirements;
        Network::NetworkTargetSelection selection;
        Sha256Digest cookedReplication;     /**< Independently retained fingerprint from the selected archive's cook. */
        Release::DistributionBuildId build; /**< Opaque distribution identity pinned alongside the numeric network build. */
    };

    /**
     * @brief Creates the version-one horo.network.schema extension for a game runtime or dedicated server.
     * @param input Frozen package, role and cook expectations.
     * @param data Final file records, signing metadata and every other extension. Exactly one nonempty asset archive is required.
     * @return Redacted evidence or a typed rejection. Append this extension last before final manifest creation and signing.
     */
    [[nodiscard]] Result<Release::ReleaseManifestExtension> NetworkSchemaReleaseMetadata(const NetworkSchemaReleaseInput &input,
                                                                                         Release::ReleaseArtifactManifestData data);

    /**
     * @brief Verifies two immutable manifests against their own network evidence and compares the selected peers.
     * @param client Independently pinned client expectations.
     * @param clientManifest Final client manifest from the release verifier.
     * @param server Independently pinned listen or dedicated server expectations.
     * @param serverManifest Final server manifest from the release verifier.
     * @return Typed rejection for stale evidence or a compatibility difference. Only None admits the pair.
     * @pre The caller authenticates manifests and verifies the associated artifact trees separately.
     */
    [[nodiscard]] Result<Network::NetworkSchemaDifference> CompareNetworkSchemaReleases(
        const NetworkSchemaReleaseInput &client, const Release::ReleaseArtifactManifest &clientManifest,
        const NetworkSchemaReleaseInput &server, const Release::ReleaseArtifactManifest &serverManifest);

    /** @brief One frozen release input paired with the host's independently verified staging receipt. */
    struct NetworkReleaseArtifact final {
        NetworkSchemaReleaseInput input;
        const Release::ReleaseArtifactManifest &manifest;
        const Release::VerifiedReleaseCandidate &verified;
    };

    /** @brief Ordered progress points for an offline check of two existing artifacts. */
    enum class NetworkReleasePhase : std::uint8_t {
        ResolveRoles,
        CompareSchemas,
        VerifyTrees
    };

    /** @brief Only Compatible admits the pair through this additional network check. */
    enum class NetworkReleaseOutcome : std::uint8_t {
        InvalidEvidence,
        Cancelled,
        Incompatible,
        Compatible
    };

    /** @brief Canonical side of a staged release pair, independent of argument order. */
    enum class NetworkReleaseSide : std::uint8_t {
        None,
        Client,
        Server
    };

    /** @brief Redacted release provenance, independent of local staging paths and input order. */
    struct NetworkArtifactIdentity final {
        Release::ReleaseCandidateId candidate;
        Sha256Digest manifest;
        bool operator==(const NetworkArtifactIdentity &) const noexcept = default;
    };

    /** @brief One terminal report. Candidate identities are populated only after both trees have passed verification. */
    struct NetworkReleaseReport final {
        NetworkReleaseOutcome outcome{NetworkReleaseOutcome::InvalidEvidence};
        NetworkReleasePhase phase{NetworkReleasePhase::ResolveRoles};
        NetworkArtifactIdentity client{};
        NetworkArtifactIdentity server{};
        Network::NetworkSchemaDifference difference{};
        NetworkReleaseSide failedTree{}; /**< First rejected tree, or None for cancellation and all other outcomes. */
        bool operator==(const NetworkReleaseReport &) const noexcept = default;
    };

    /** @brief Optional synchronous host notification. Implementations must leave the borrowed inputs and trees unchanged. */
    class INetworkReleaseProgress {
    public:
        virtual ~INetworkReleaseProgress() = default;
        /** @brief Report a phase before starting work. @param phase Current operation phase. */
        virtual void Started(NetworkReleasePhase phase) noexcept = 0;

        /** @brief Called before tree revalidation, client first. Cancel here to skip the read.
         * @param side Client or Server. No path or receipt is exposed.
         */
        virtual void CheckingTree(NetworkReleaseSide side) noexcept {
            (void)side;
        }
    };

    /**
     * @brief Compare two independently verified release candidates in deterministic client/server order without rebuilding them.
     * @param first One frozen product and its release receipt.
     * @param second Opposite role, either client or listen/dedicated server.
     * @param cancellation Host stop token checked at phase boundaries and between tree checks.
     * @param progress Optional progress observer on the calling thread.
     * @return Path-free result retaining exact manifest identities and any stable mismatch.
     * @pre Keep both trees quiescent and inputs alive for this call. Signing and promotion remain with the release host.
     */
    [[nodiscard]] NetworkReleaseReport CheckNetworkReleasePair(const NetworkReleaseArtifact &first, const NetworkReleaseArtifact &second,
                                                               CancellationToken cancellation = {},
                                                               INetworkReleaseProgress *progress = nullptr);

    /**
     * @brief Adapts the shared schema comparison to the release pipeline's Compatibility smoke slot.
     *
     * Install one probe per verification job. Both frozen inputs borrow host-owned immutable declarations
     * that must outlive the job. The peer manifest and verification receipt are retained by value.
     * The release owner chooses signing and other smoke requirements for both candidates.
     */
    class NetworkReleaseCompatibilityProbe final : public Release::IReleaseCandidateSmokeProbe {
    public:
        /** @brief Pin the opposing artifact for the duration of a client or server verification.
         * @param candidate Expected declarations and target being checked by VerifyReleaseCandidate.
         * @param peer Expected declarations and target of the previously verified opposite role.
         * @param manifest Final canonical manifest for the opposite role.
         * @param verified Independent tree verification evidence for that exact manifest.
         */
        NetworkReleaseCompatibilityProbe(NetworkSchemaReleaseInput candidate, NetworkSchemaReleaseInput peer,
                                         Release::ReleaseArtifactManifest manifest, Release::VerifiedReleaseCandidate verified);

        /** @brief Identifies the release smoke contract. @return Compatibility. */
        [[nodiscard]] Release::ReleaseCandidateSmokeKind Kind() const noexcept override;

        /** @brief Compare both products and revalidate the peer tree at the compatibility boundary.
         * @param root Quiescent candidate location checked by the release verifier before and after the probe.
         * @param manifest Candidate manifest supplied by the release verifier.
         * @return Success only for compatible, current evidence. Errors expose no filesystem or credential data.
         * @pre Call through VerifyReleaseCandidate, with both artifact trees quiescent.
         */
        [[nodiscard]] Result<void> Check(const std::filesystem::path &root, const Release::ReleaseArtifactManifest &manifest) override;

    private:
        NetworkSchemaReleaseInput candidate_;
        NetworkSchemaReleaseInput peer_;
        Release::ReleaseArtifactManifest manifest_;
        Release::VerifiedReleaseCandidate verified_;
    };
}  // namespace Horo::Application
