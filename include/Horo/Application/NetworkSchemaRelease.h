#pragma once

/**
 * @file NetworkSchemaRelease.h
 * @brief Opt-in binding of network compatibility evidence to game release artifacts.
 */

#include "Horo/Network/NetworkSchemaManifest.h"
#include "Horo/Release/ReleaseArtifactManifest.h"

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
}  // namespace Horo::Application
