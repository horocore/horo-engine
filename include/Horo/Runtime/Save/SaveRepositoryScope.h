#pragma once

/**
 * @file SaveRepositoryScope.h
 * @brief Identity and optimistic concurrency boundary for optional server persistence.
 */

#include "Horo/Runtime/Save/SaveIdentity.h"

namespace Horo::Runtime {
    struct SavePartitionIdentityTag;
    struct SaveTimelineIdentityTag;
    using SavePartitionId = PersistentSaveIdentity<SavePartitionIdentityTag>;
    using SaveTimelineId = PersistentSaveIdentity<SaveTimelineIdentityTag>;

    /** @brief Trusted server authority for one independently published partition. */
    struct SaveRepositoryScope final {
        ProductStorageId product;
        EnvironmentStorageId environment;
        ServerStorageOwnerId owner;
        SaveWorldId world;
        SavePartitionId partition;
        SaveTimelineId timeline;

        /** @brief Every component must refer to a concrete authority. */
        [[nodiscard]] bool IsValid() const noexcept {
            return product.IsValid() && environment.IsValid() && owner.IsValid() && world.IsValid() && partition.IsValid() &&
                   timeline.IsValid();
        }

        [[nodiscard]] constexpr auto operator<=>(const SaveRepositoryScope &) const noexcept = default;
    };

    /** @brief Committed revision and writer epoch. Both start at one and must never wrap. */
    struct SaveRepositoryHead final {
        SaveRepositoryScope scope;
        std::uint64_t epoch{};
        std::uint64_t revision{};

        /** @brief An unbound or unversioned head never authorizes a read or a write. */
        [[nodiscard]] bool IsValid() const noexcept {
            return scope.IsValid() && epoch != 0 && revision != 0;
        }

        [[nodiscard]] constexpr auto operator<=>(const SaveRepositoryHead &) const noexcept = default;
    };
}  // namespace Horo::Runtime
