#pragma once

/** @file TriggerVolumeBinding.h @brief Shared project evidence for trigger authoring and runtime definitions. */

#include "Horo/Assets/AssetDependency.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Physics/PhysicsCollisionSchema.h"

#include <cstdint>

namespace Horo::Runtime {
    /** @brief Portable project authority for converting legacy trigger authoring values.
     * @details These are validation constraints, never replacement collider behavior. Runtime world/filter
     * generations and leases are deliberately absent; the installed schema must have identical semantics.
     */
    struct TriggerVolumeProjectBinding final {
        std::uint64_t collisionSchemaFingerprint{}; /**< Semantic identity of the validated project collision schema. */
        Physics::CollisionProfileId profile;        /**< Exact selected sensor profile; no default substitution. */
        Assets::AssetDependency material;           /**< Real project-owned cooked material requirement. */
        std::uint64_t materialSourceRevision{};     /**< Portable authored revision, never a runtime lease epoch. */
        Sha256Digest materialPayloadDigest;         /**< Digest of immutable cooked payload bytes, excluding the artifact envelope. */
        [[nodiscard]] bool operator==(const TriggerVolumeProjectBinding &) const noexcept = default;
    };
}  // namespace Horo::Runtime

namespace Horo::SceneSource {
    /** @brief Owned project capture for one conversion operation; no mutable project service is retained.
     * @details The host supplies the selected project profile/material and exact captured semantics. The live
     * filter generation is only an operation freshness fence, never written into cooked scene evidence.
     */
    struct TriggerVolumeConversionContext final {
        Runtime::TriggerVolumeProjectBinding binding;
        std::uint64_t collisionFilterGeneration{};
        Sha256Digest materialSourceDigest; /**< Exact source-byte fence used by the cook host; never runtime behavior. */
        [[nodiscard]] bool operator==(const TriggerVolumeConversionContext &) const noexcept = default;
    };
}  // namespace Horo::SceneSource
