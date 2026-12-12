#pragma once

/**
 * @file NetworkServerRelease.h
 * @brief Dedicated server inventory assembly against a frozen release plan and approved product inputs.
 */

#include "Horo/Application/NetworkSchemaRelease.h"

#include <optional>
#include <vector>

namespace Horo::Application {
    /**
     * @brief Final post-sign inputs for a desktop dedicated server with a single cooked archive.
     *
     * The release host supplies approved records from its role-specific build graph, never a directory scan.
     * Scene and Gameplay own validation of their canonical, public manifest extensions for this exact cook.
     * Paths are portable, relative to the candidate root. Both plan and network declarations are borrowed.
     */
    struct NetworkServerReleaseInput final {
        const Release::ReleaseExecutionPlan &plan;
        NetworkSchemaReleaseInput network;
        Release::ReleaseCandidateId candidate;
        Release::ReleaseArtifactRecord executable; /**< Dedicated entry point inside bin/. */
        Release::ReleaseArtifactRecord archive;    /**< Role-filtered assets.horo. */
        Release::ReleaseManifestExtension gameplay;
        Release::ReleaseManifestExtension scene;
        std::vector<Release::ReleaseArtifactRecord> libraries; /**< Explicitly selected runtime binaries inside bin/. */
        std::vector<Release::ReleaseArtifactRecord> notices;   /**< Public notices and optional checksums.txt. */
        std::vector<std::string> additionalFeatures;           /**< Explicit opt-ins beyond network. */
        std::vector<Release::ReleaseManifestExtension> additionalEvidence;
        std::optional<Release::ReleaseManifestSigning> signing;
        std::uint32_t archiveFormatVersion{1};
    };

    /**
     * @brief Assemble canonical server metadata without activating providers or serializing private release inputs.
     * @param input Exact build outputs and independently admitted declarations.
     * @return Final manifest to authenticate and stage, or a redacted typed rejection.
     * @pre Signing that changes packaged bytes must already have finished. Separate symbol products stay outside this inventory.
     */
    [[nodiscard]] Result<Release::ReleaseArtifactManifest> AssembleNetworkServerManifest(const NetworkServerReleaseInput &input);

    /**
     * @brief Check the entire expected inventory against the final verifier receipt and current tree.
     * @param input Original frozen server expectations.
     * @param verified Evidence from VerifyReleaseCandidate under the release host's trust and smoke policy.
     * @return Success only for the exact assembled server tree, including any authenticated envelope.
     * @pre Keep the verified root quiescent throughout verification and publication.
     */
    [[nodiscard]] Result<void> VerifyNetworkServerArtifact(const NetworkServerReleaseInput &input,
                                                           const Release::VerifiedReleaseCandidate &verified);
}  // namespace Horo::Application
