#pragma once

/** @file CharacterRestoreInput.h @brief Scene-owned correspondence to the reconstructed Physics snapshot. */
#include "Horo/Physics/CharacterStateProjection.h"

namespace Horo::Character::Detail {
    /** @brief Complete support reprojection from the pinned candidate, never trusted from archive bytes. */
    struct RestoredSupport final {
        CharacterSupportResolution resolution;
        Physics::PhysicsQueryMaterial material;
        CharacterMaterialSource materialSource{};
        std::optional<Physics::PhysicsSurfaceEvidence> surface;
        CharacterSemanticSurfaceSource surfaceSource{};
        Math::Vec3 point;
    };

    /** @brief One freshly issued Character slot in canonical authored order. */
    struct CharacterRestoreTarget final {
        CharacterControllerHandle handle;
        std::optional<RestoredSupport> support;
    };

    /** @brief Borrowed only while the host fences Scene, Physics and authored policy resolution. */
    struct CharacterRestoreInput final {
        std::span<const std::byte> bytes;
        CharacterCheckpointHeaderV1 expected;
        std::span<const CharacterStateBinding> roster;
        std::span<const CharacterRestoreTarget> targets;
        CharacterStateLimits limits{};
    };
}  // namespace Horo::Character::Detail
