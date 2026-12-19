#pragma once

/** @file DestructionSceneRestore.h
 * @brief Stage canonical destruction state with the exact Physics reservation that will publish it.
 */
#include "Horo/Destruction/DestructionRestore.h"
#include "Horo/Destruction/DestructionScenePublication.h"

namespace Horo::Destruction {
    /** @brief Physics reservation whose immutable checkpoint evidence lives until publication or rollback. */
    class IDestructionRestorePhysics : public IDestructionSceneReceipt {
    public:
        /** @brief Returns the reservation's motion evidence, or null for a target without active chunks. */
        [[nodiscard]] virtual const DestructionPhysicsCaptureReceipt *Motion() const noexcept = 0;
    };

    /** @brief Read-only host view of one restore attempt, accessed only on the serialized Scene owner. */
    class DestructionRestoreRoot final {
    public:
        /** @brief Borrow the restored root after aggregate publication. Rejected attempts always return null. */
        [[nodiscard]] const DecodedDestructionSaveState *Published() const noexcept {
            return published_.get();
        }

    private:
        friend class DestructionRestoreReceipt;
        std::unique_ptr<const DecodedDestructionSaveState> published_;
    };

    /** @brief The Scene owns the candidate. The host retains the read-only root for this exact occurrence. */
    struct PreparedDestructionSceneRestore final {
        std::unique_ptr<Runtime::SceneStructuralCandidate> candidate;
        std::shared_ptr<const DestructionRestoreRoot> root;
    };

    /** @brief Reserve all representations before exposing the recovered semantic state.
     * @param ticket Destination occurrence and installed artifact. Only activation is permitted.
     * @param source Original canonical record. @param input Host plan with preparedPhysics unset.
     * @param physics Exclusive Physics reservation providing its own motion proof.
     * @param render Required only for a rendered scene. @param limits Decode and reconciliation ceilings.
     * @return Candidate and private observation slot, or a typed error releasing all reservations.
     */
    [[nodiscard]] Result<PreparedDestructionSceneRestore> PrepareDestructionSceneRestore(
        const DestructionSceneTicket &ticket, Runtime::CanonicalValueReader source, DestructionRestoreInput input,
        std::unique_ptr<IDestructionRestorePhysics> physics, std::unique_ptr<IDestructionSceneReceipt> render,
        const DestructionCanonicalLimits &limits = {});
}  // namespace Horo::Destruction
