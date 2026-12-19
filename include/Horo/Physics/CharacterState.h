#pragma once

/** @file CharacterState.h @brief Transport-independent Character continuation for a joined world checkpoint. */
#include "Horo/Foundation/Sha256.h"
#include "Horo/Math/WorldCoordinate64.h"
#include "Horo/Physics/CharacterControllerContracts.h"

#include <span>
#include <vector>

namespace Horo::Character {
    /** @brief Authoritative world cut. The fingerprint includes the solver, build and fixed-step policy. */
    struct CharacterCheckpointHeaderV1 final {
        std::uint32_t semanticVersion{1};
        std::uint32_t commandProtocol{1};
        std::uint64_t committedTick{};
        std::uint64_t sceneRevision{};
        std::uint64_t structuralRevision{};
        std::uint64_t worldIdentity{};
        std::uint64_t originRevision{};
        Math::WorldCoordinate64 origin;
        std::uint64_t collisionSchema{};
        std::uint64_t profileRevision{};
        Sha256Digest physicsCheckpoint;
        Sha256Digest determinismFingerprint;
        bool operator==(const CharacterCheckpointHeaderV1 &) const noexcept = default;
    };

    /** @brief Exact authored identity and revisions. Never a controller slot or generation from a running process. */
    struct CharacterStateBinding final {
        std::uint64_t object{};
        std::uint64_t component{};
        std::uint64_t descriptorRevision{};
        std::uint64_t interactionRevision{};
        bool operator==(const CharacterStateBinding &) const noexcept = default;
    };

    /** @brief Physics checkpoint identities. Zero body denotes static geometry, zero child the whole shape. */
    struct CharacterSupportBinding final {
        std::uint64_t body{};
        std::uint64_t shape{};
        std::uint64_t child{};
        Physics::SurfaceMaterialId surface;
        bool operator==(const CharacterSupportBinding &) const noexcept = default;
    };

    /** @brief A moving base must resolve to this exact published pose in the paired Physics checkpoint. */
    struct CharacterPlatformState final {
        Math::Vec3 localContact;
        Math::Vec3 localNormal{0, 1, 0};
        Physics::PhysicsPose localRoot;
        Physics::PhysicsPose sampledPose;
        Physics::PhysicsMotionType motion{Physics::PhysicsMotionType::Kinematic};
        bool operator==(const CharacterPlatformState &) const noexcept = default;
    };

    /** @brief Committed support only. Contacts, callbacks and native query caches are transient. */
    struct CharacterGroundState final {
        CharacterSupportBinding binding;
        Math::Vec3 normal{0, 1, 0};
        float distance{};
        std::optional<CharacterPlatformState> platform;
        bool operator==(const CharacterGroundState &) const noexcept = default;
    };

    /** @brief One active controller. Current movement uses instantaneous stance changes and no pending reaction stream. */
    struct CharacterControllerStateV1 final {
        CharacterStateBinding binding;
        std::uint64_t sourceTick{};
        std::uint64_t revision{};
        std::uint64_t movementRevision{};
        std::uint64_t sequence{};         /**< Last producer sequence, unchanged by Scene-only commands. */
        std::uint64_t movementSequence{}; /**< Committed locomotion result, zero after spawn or teleport. */
        std::uint64_t teleportTick{};
        CharacterRootMotionSource rootMotion;
        Math::Vec3 position; /**< Exact binary32 offset from header.origin. No millimeter rounding on export. */
        Math::Quaternion heading;
        Math::Vec3 up{0, 1, 0};
        Math::Vec3 velocity;
        Math::Vec3 gravityVelocity;
        CharacterStance stance{};
        CharacterCollisionFlags collisions{};
        bool sliding{};
        bool revalidateGround{};
        float customRadius{}; /**< Only explicitly changed geometry is durable. */
        float customHalfHeight{};
        std::optional<CharacterGroundState> ground;
        bool operator==(const CharacterControllerStateV1 &) const noexcept = default;
    };

    /** @brief Detached state in strictly ascending authored object/component order. */
    struct CanonicalCharacterStateV1 final {
        CharacterCheckpointHeaderV1 header;
        std::vector<CharacterControllerStateV1> controllers;
        bool operator==(const CanonicalCharacterStateV1 &) const noexcept = default;
    };

    /** @brief Independent host budgets on both sides of the codec. */
    struct CharacterStateLimits final {
        static constexpr std::uint32_t MaximumControllers = 65536; /**< Absolute version-one roster ceiling. */
        std::uint32_t controllers{4096};
        std::size_t bytes{2 * 1024 * 1024};
    };

    /** @brief Single bounded Character wire grammar for Save, replay and replication. */
    struct CharacterStateCodecV1 final {
        /** @brief Encode a complete immutable cut with exact table and world digests.
         * @param state Canonical ordered population. @param limits Admission bounds.
         * @return Owned bytes or a typed rejection before any publication.
         */
        [[nodiscard]] static Result<std::vector<std::byte>> Encode(const CanonicalCharacterStateV1 &state,
                                                                   CharacterStateLimits limits = {});
        /** @brief Verify grammar, digests and complete compatibility before returning any rows.
         * @param bytes Exact payload. @param expected Independently pinned world and Physics cut.
         * @param roster Exact destination controller descriptors in canonical order. @param limits Admission bounds.
         * @return Detached continuation only. The aggregate owner must resolve support before activation.
         */
        [[nodiscard]] static Result<CanonicalCharacterStateV1> Decode(std::span<const std::byte> bytes,
                                                                      const CharacterCheckpointHeaderV1 &expected,
                                                                      std::span<const CharacterStateBinding> roster,
                                                                      CharacterStateLimits limits = {});
    };
}  // namespace Horo::Character
