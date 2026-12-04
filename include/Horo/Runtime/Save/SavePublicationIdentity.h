#pragma once

/**
 * @file SavePublicationIdentity.h
 * @brief Save publication identities shared by catalogs and archive metadata.
 */

#include "Horo/Foundation/Sha256.h"
#include "Horo/Runtime/Save/SaveIdentity.h"

namespace Horo::Runtime {
    struct SaveProjectIdentityTag;
    struct SaveBaseSceneIdentityTag;

    /** @brief Stable project identity recorded by save metadata. */
    using SaveProjectId = PersistentSaveIdentity<SaveProjectIdentityTag>;
    /** @brief Stable base-scene asset identity recorded by save metadata. */
    using SaveBaseSceneId = PersistentSaveIdentity<SaveBaseSceneIdentityTag>;

    /** @brief Typed logical-state digest, distinct from archive byte integrity. */
    struct CanonicalStateHash final {
        Sha256Digest value; /**< Domain-separated digest of canonical logical state. */
        [[nodiscard]] constexpr auto operator<=>(const CanonicalStateHash &) const noexcept = default;
    };

    /** @brief Typed immutable archive-content digest carried by the integrity trailer. */
    struct ArchiveContentHash final {
        Sha256Digest value; /**< Domain-separated digest of the finalized preamble and payload. */
        [[nodiscard]] constexpr auto operator<=>(const ArchiveContentHash &) const noexcept = default;
    };
}  // namespace Horo::Runtime
