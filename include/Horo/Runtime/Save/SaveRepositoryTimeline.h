#pragma once

/**
 * @file SaveRepositoryTimeline.h
 * @brief Detached restore planning for one server-owned repository partition.
 *
 * The host supplies trusted receipts and independent product restore drills. Save checks
 * checkpoint identity, lineage, writer fencing and client generations. The host retains
 * the original checkpoint and atomically installs the selected route with its audit.
 */

#include "Horo/Foundation/Sha256.h"
#include "Horo/Runtime/Save/SaveRepository.h"

#include <span>
#include <string>
#include <string_view>

namespace Horo::Runtime {
    struct SaveRepositoryOperatorTag;
    /** @brief Opaque operator identity resolved by the host, never a display name. */
    using SaveRepositoryOperatorId = PersistentSaveIdentity<SaveRepositoryOperatorTag>;

    /** @brief Publication receipt and marker readback at the same head, plus independently verified product state. */
    struct SaveRepositoryRestoreEvidence final {
        const SaveRepositoryResult &publication;
        const SaveRepositoryResult &readback;
        Sha256Digest canonicalState;
    };

    /** @brief Explicit authority for one destructive route change, bound to the exact selected heads and marker. */
    struct SaveRepositoryRollbackDecision final {
        SaveRepositoryMutationId mutation;
        SaveRepositoryOperatorId actor;
        SaveRecordId checkpoint;
        SaveRepositoryHead expected;
        SaveRepositoryHead replacement;
    };

    /** @brief Host acknowledgement of a completed client resynchronization following one specific promotion. */
    struct SaveRepositoryResyncReceipt final {
        SaveRepositoryMutationId promotion;
        SaveRepositoryHead synchronized;
    };

    /** @brief Audit evidence to persist with the authoritative route change. No checkpoint payload or private text. */
    struct SaveRepositoryPromotion final {
        SaveRepositoryRollbackDecision decision;
        SaveRepositoryHead source;
        SaveRepositoryHead fenced;
        SaveSchemaVersion schema;
        Sha256Digest markerDigest;
        Sha256Digest canonicalState;

        /** @brief Checks an authenticated resync and exact observed head before admitting post-rollback work.
         * @param current Current authoritative branch head.
         * @param expected Head pinned by the incoming command.
         * @param receipt Host-confirmed client resynchronization under this decision.
         * @return False for the discarded timeline, wrong decision, old writer epoch or stale client state.
         */
        [[nodiscard]] bool AllowsCommands(SaveRepositoryHead current, SaveRepositoryHead expected,
                                          SaveRepositoryResyncReceipt receipt) const noexcept;
    };

    /** @brief Immutable named restore point and independently verified candidate. The checkpoint key owns identity. */
    class SaveRepositoryTimeline final {
    public:
        /**
         * @brief Checks checkpoint readbacks and product restore proofs before the active writer is disturbed.
         * @param name Display alias of 1-64 lowercase letters, digits, hyphens or underscores.
         * @param checkpoint Stable checkpoint key on both branches.
         * @param expected Current active head, pinned before starting this operation.
         * @param source Historical evidence on the active timeline. Each evidence page is bounded to 4096 records and 4 MiB.
         * @param branch Evidence for a fresh timeline in the same partition.
         * @param retired Host-owned complete set of retired timeline IDs, bounded at 64. Never silently truncate.
         * @return A detached verified plan or a typed rejection. No input is changed.
         */
        [[nodiscard]] static Result<SaveRepositoryTimeline> Prepare(std::string_view name, SaveRecordId checkpoint,
                                                                    SaveRepositoryHead expected, SaveRepositoryRestoreEvidence source,
                                                                    SaveRepositoryRestoreEvidence branch,
                                                                    std::span<const SaveTimelineId> retired);

        /** @brief Returns the checked display alias. @return A view valid while the plan remains pinned. */
        [[nodiscard]] std::string_view Name() const noexcept {
            return name_;
        }

        /**
         * @brief Rechecks both exact heads under exclusive host routing authority.
         * @param decision Explicit operator consent for this checkpoint and pair of heads.
         * @param prior Current health after draining, fencing once and closing the displaced writer.
         * @param candidate Current health of the isolated, drained and available replacement.
         * @return Evidence for a conditional promotion. The host must persist it and switch routing atomically under the same lease.
         */
        [[nodiscard]] Result<SaveRepositoryPromotion> PlanPromotion(SaveRepositoryRollbackDecision decision, SaveRepositoryHealth prior,
                                                                    SaveRepositoryHealth candidate) const;

    private:
        SaveRepositoryTimeline() = default;
        std::string name_;
        SaveRecordId checkpoint_;
        SaveRepositoryHead source_;
        SaveRepositoryHead expected_;
        SaveRepositoryHead branch_;
        SaveSchemaVersion schema_;
        Sha256Digest markerDigest_;
        Sha256Digest canonicalState_;
    };
}  // namespace Horo::Runtime
