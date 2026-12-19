#pragma once

/** @file DestructionRestore.h
 * @brief Detached destruction restore with explicit chunk migration and paired Physics evidence.
 */
#include "Horo/Destruction/DestructionSaveCapture.h"

namespace Horo::Destruction {
    /** @brief Stable source and destination keys in a host-approved, lossless revision migration. */
    struct DestructionChunkRemap final {
        DestructionChunkId source;
        DestructionChunkId destination;
    };

    /** @brief Borrowed migration recipe. Version one preserves ordinal, support cursor and policy semantics.
     * @details One row per source chunk in canonical order. Splits, merges and reordered support traversal require
     * another migration version. Neither archive bytes nor renderer geometry can authorize a migration.
     */
    struct DestructionRestoreMigration final {
        FractureArtifactContentIdentity source;
        FractureArtifactContentIdentity destination;
        std::span<const DestructionChunkRemap> chunks;
        std::uint32_t seedVersion{};
        std::uint32_t version{1};
    };

    /** @brief Source identities pinned independently by the aggregate restore plan before reading participant bytes.
     * @details The fence carries the host cancellation token. The revision is the expected saved revision,
     * not the current live revision which may have advanced since capture.
     */
    struct DestructionRestoreBinding final {
        DestructionSaveCaptureFence fence;
        DestructionHandle target;
        DestructionStateRevision revision;
        DestructionConfigurationRevision configuration;
        DestructionFeatureSet effectiveFeatures;
    };

    /** @brief Immutable host observations borrowed only through restore preparation. */
    struct DestructionRestoreInput final {
        DestructionCanonicalArtifactView original;
        DestructionCanonicalArtifactView installed;
        std::optional<DestructionRestoreMigration> migration;
        const DestructionPhysicsCaptureReceipt *preparedPhysics{}; /**< From the staged Physics checkpoint. */
        DestructionRestoreBinding expected;
    };

    /** @brief Prepare detached semantics for aggregate publication alongside the matching staged Physics owner.
     * @param source Exact canonical save record. @param input Host-pinned artifacts and independent motion evidence.
     * @param limits Finite decode and migration profile.
     * @return An owned replacement candidate or an error before any live roots are touched.
     * @details Scene activation must revalidate generation and publish both owners at the same commit gate.
     */
    [[nodiscard]] Result<DecodedDestructionSaveState> PrepareDestructionRestore(Runtime::CanonicalValueReader source,
                                                                                const DestructionRestoreInput &input,
                                                                                const DestructionCanonicalLimits &limits = {});
}  // namespace Horo::Destruction
