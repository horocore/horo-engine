#pragma once

/**
 * @file SavePersistentEntity.h
 * @brief Detached ownership and deletion records for one server repository partition.
 *
 * The repository scope and PersistentEntityId together identify a row. Its generation
 * is the durable incarnation used by Scene references, independent of the writer epoch
 * and partition revision. No runtime handles, cell residency or replicated state enter
 * this boundary.
 */

#include "Horo/Runtime/Save/SaveRepositoryScope.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Horo::Runtime {
    struct SaveEntityOwnerIdentityTag;
    /** @brief Stable product-defined owner within a partition, such as a persistent cell or inventory. */
    using SaveEntityOwnerId = PersistentSaveIdentity<SaveEntityOwnerIdentityTag>;

    /** @brief A missing owner is an explicit tombstone for this incarnation, never an unused identity. */
    struct SavePersistentEntityRecord final {
        PersistentEntityId identity;
        std::uint64_t generation{};
        std::optional<SaveEntityOwnerId> owner;

        [[nodiscard]] constexpr auto operator<=>(const SavePersistentEntityRecord &) const noexcept = default;
    };

    /** @brief The proposed owner must belong to the same authority, partition and timeline. */
    struct SaveEntityDestination final {
        SaveRepositoryScope scope;
        SaveEntityOwnerId owner;
    };

    /** @brief Only explicit respawn may advance an existing identity to a fresh incarnation. */
    enum class SaveEntityAction : std::uint8_t {
        Invalid,
        Create,
        Transfer,
        Delete,
        Respawn
    };

    /** @brief Compare one row against the pinned head. A batch may address each identity only once. */
    struct SavePersistentEntityChange final {
        SaveEntityAction action{};
        PersistentEntityId identity;
        std::uint64_t expectedGeneration{};               /**< Zero only for the first creation. */
        std::optional<SaveEntityOwnerId> expectedOwner;   /**< Required for transfer and deletion. */
        std::optional<SaveEntityDestination> destination; /**< Required unless deleting. */
    };

    /** @brief Trusted ceilings including tombstones. Exhaustion rejects the batch without evicting deletion evidence. */
    struct SavePersistentEntityPolicy final {
        std::size_t maximumRecords{65'536};
        std::size_t maximumTombstones{65'536};
        std::size_t maximumChanges{4'096};
        bool allowRespawn{};
    };

    /** @brief Immutable identity-sorted ownership table. Preparing a successor confers no publication authority. */
    class SavePersistentEntitySnapshot final {
    public:
        /**
         * @brief Admits a trusted complete cut on startup or fenced writer handoff.
         * @param head Exact repository authority and version.
         * @param records Complete ownership and tombstone evidence, never a partial cell scan.
         * @param policy Trusted immutable limits and respawn authority. The default limits are hard ceilings.
         * @return Immutable candidate or a typed identity, policy, capacity or allocation failure.
         */
        [[nodiscard]] static Result<SavePersistentEntitySnapshot> Create(SaveRepositoryHead head,
                                                                         std::span<const SavePersistentEntityRecord> records = {},
                                                                         SavePersistentEntityPolicy policy = {});

        /**
         * @brief Stages a complete successor. Transfers preserve incarnation and deletion retains the final generation.
         * @param expected Exact head captured before preparing the mutation.
         * @param changes Nonempty unordered set of independent mutations to this partition.
         * @return Complete next revision or failure. The repository must recheck the expected head at atomic publication.
         */
        [[nodiscard]] Result<SavePersistentEntitySnapshot> Apply(SaveRepositoryHead expected,
                                                                 std::span<const SavePersistentEntityChange> changes) const;

        /** @brief Identifies the immutable cut. @return Invalid after ownership transfer. */
        [[nodiscard]] SaveRepositoryHead Head() const noexcept {
            return records_ ? head_ : SaveRepositoryHead{};
        }

        /** @brief Returns all rows, including tombstones. @return View borrowed from the pinned snapshot. */
        [[nodiscard]] std::span<const SavePersistentEntityRecord> Records() const & noexcept {
            return records_ ? std::span<const SavePersistentEntityRecord>{*records_} : std::span<const SavePersistentEntityRecord>{};
        }

        std::span<const SavePersistentEntityRecord> Records() const && = delete;

        /** @brief Looks up a row within this partition. @param identity Exact persistent entity ID.
         * @return A live row, a tombstone, or no row for an unknown identity.
         */
        [[nodiscard]] std::optional<SavePersistentEntityRecord> Find(PersistentEntityId identity) const noexcept;

    private:
        SavePersistentEntitySnapshot(SaveRepositoryHead head, SavePersistentEntityPolicy policy,
                                     std::vector<SavePersistentEntityRecord> rows);
        SaveRepositoryHead head_;
        SavePersistentEntityPolicy policy_;
        std::shared_ptr<const std::vector<SavePersistentEntityRecord>> records_;
    };
}  // namespace Horo::Runtime
