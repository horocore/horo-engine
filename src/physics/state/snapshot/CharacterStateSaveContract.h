#pragma once

/** @file CharacterStateSaveContract.h @brief Runtime Save boundary for a joined Character and Physics cut. */
#include "Horo/Physics/CharacterStateProjection.h"
#include "Horo/Physics/CharacterWorld.h"
#include "Horo/Physics/PhysicsStateSnapshot.h"
#include "Horo/Runtime/Save/SaveCaptureSnapshot.h"

#include <functional>
#include <memory>
#include <thread>
#include <utility>

namespace Horo::Character::Detail {
    struct CharacterRestoreInput;
}

namespace Horo::Physics {
    class PhysicsWorld;
}

namespace Horo::Physics::Detail {
    /** @brief Stable content supplied independently of the live solver and process-local controller handles. */
    struct CharacterSaveProfile final {
        std::uint64_t sceneRevision{};
        std::uint64_t worldIdentity{};
        std::uint64_t originRevision{};
        Math::WorldCoordinate64 origin;
        std::uint64_t collisionSchema{};
        std::uint64_t profileRevision{};
    };

    /** @brief Compute the exact required header from trusted Scene metadata and the independently decoded solver. */
    [[nodiscard]] Character::CharacterCheckpointHeaderV1 CharacterSaveHeader(const CharacterSaveProfile &, std::uint64_t structuralRevision,
                                                                             const PhysicsStateWorldView &,
                                                                             const PhysicsStateCompatibility &,
                                                                             std::span<const std::byte> solver);

    /** @brief The host pins the same Physics lease emitted by its dependency for this operation. */
    struct CharacterSaveCut final {
        Runtime::RuntimeSaveCaptureProvenance provenance;
        PhysicsStateSnapshotLease physics;
        Character::CharacterCheckpointHeaderV1 expected;
        std::vector<Character::CharacterStateBinding> roster;
        std::vector<std::byte> bytes;
    };

    /** @brief Required only for scenes with a participating Character owner. */
    [[nodiscard]] Runtime::CanonicalStateParticipantDescriptor CharacterStateSaveDescriptor();

    /** @brief Read the host-pinned immutable cut after the Physics participant has captured. Reusing the record at a later cut is
     * forbidden. */
    class CharacterStateSaveAdapter final : public Runtime::ICanonicalStateAdapter {
    public:
        using Source = std::function<std::shared_ptr<const CharacterSaveCut>()>;

        explicit CharacterStateSaveAdapter(Source source) : source_(std::move(source)) {}

        [[nodiscard]] Result<Runtime::CanonicalCaptureDisposition> Capture(const Runtime::CanonicalCaptureContext &context,
                                                                           Runtime::ICanonicalCaptureSink &sink) const override;

        /** @brief Acquire both participant payloads at the same owner barrier, before either record enters Save.
         * @param world Active Character owner. @param physics Paired solver configured with stable identity bindings.
         * @param provenance Scene and registry cut. @param profile Approved content identities.
         * @param sources Complete authored controller and support bindings. @return One cut or no retained solver slot.
         */
        [[nodiscard]] static Result<CharacterSaveCut> CaptureJoined(Character::CharacterWorld &world, PhysicsWorld &physics,
                                                                    const Runtime::RuntimeSaveCaptureProvenance &provenance,
                                                                    const CharacterSaveProfile &profile,
                                                                    std::span<const Character::CharacterStateSource> sources);

        /** @brief Stage controllers against the exact reconstructed solver before publishing either owner.
         * @param candidate Fresh controller population detached from gameplay.
         * @param physics Reconstructed solver with a spare snapshot slot for verification.
         * @param input Canonical record, independent content requirements and fresh support bindings.
         * @return Prepared Character owner or typed rejection without activating the staged world.
         */
        [[nodiscard]] static Result<std::unique_ptr<Character::CharacterWorld>> PrepareRestore(
            std::unique_ptr<Character::CharacterWorld> candidate, PhysicsWorld &physics,
            const Character::Detail::CharacterRestoreInput &input);

    private:
        Source source_;
        std::thread::id owner_{std::this_thread::get_id()};
    };
}  // namespace Horo::Physics::Detail
