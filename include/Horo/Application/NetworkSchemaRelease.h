#pragma once

/**
 * @file NetworkSchemaRelease.h
 * @brief Opt-in binding of network compatibility evidence to game release artifacts.
 */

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
