#pragma once

/** @file CharacterStateProjection.h @brief Owner-lane projection and detached support reconciliation. */
#include "Horo/Physics/CharacterState.h"
#include "Horo/Physics/CharacterWorld.h"
#include "Horo/Physics/PhysicsStateSnapshot.h"

namespace Horo::Character {
    /** @brief One transient association from an authoritative Scene and Physics identity map. */
    struct CharacterStateSource final {
        CharacterStateBinding binding;
        CharacterControllerHandle controller;
        std::optional<Physics::PhysicsStateBodyBinding> body;
        std::optional<Physics::PhysicsStateShapeBinding> shape;
    };

    /** @brief Capture the exact spawned population at a joined fixed-step barrier.
     * @param world Active owner. Local replay history is optional. @param physics Paired idle solver.
     * @param cut Pinned world and content evidence. @param roster Ordered authored bindings.
     * @param limits Storage budget. @return Canonical payload without queued input or runtime handles.
     */
    [[nodiscard]] Result<std::vector<std::byte>> CaptureCharacterState(CharacterWorld &world, Physics::PhysicsWorld &physics,
                                                                       const CharacterCheckpointHeaderV1 &cut,
                                                                       std::span<const CharacterStateSource> roster,
                                                                       CharacterStateLimits limits = {});

    /** @brief Fresh support evidence from the reconstructed Physics candidate. */
    struct CharacterSupportResolution final {
        CharacterSupportBinding binding;
        Physics::ShapeHandle shape;
        std::optional<Physics::BodyHandle> body;
    };

    /** @brief Rebuild the private movement attachment only against the exact restored body pose.
     * @param state Decoded semantic support. @param resolved Pinned stable-to-current Physics mapping.
     * @param query Current candidate query context. @param sourceTick Original committed support tick.
     * @return Fresh attachment, an empty static support, or rejection of the entire staging attempt.
     */
    [[nodiscard]] Result<std::optional<CharacterPlatformAttachment>> ResolveCharacterSupport(const CharacterGroundState &state,
                                                                                             const CharacterSupportResolution &resolved,
                                                                                             const CharacterPhysicsQueryContext &query,
                                                                                             std::uint64_t sourceTick);
}  // namespace Horo::Character
