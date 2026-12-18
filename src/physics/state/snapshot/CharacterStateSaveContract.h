#pragma once

/** @file CharacterStateSaveContract.h @brief Runtime Save boundary for a joined Character and Physics cut. */
#include "Horo/Physics/CharacterState.h"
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
