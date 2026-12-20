#pragma once

/**
 * @file InterestPolicy.h
 * @brief Bounded read-only composition of spatial and session routing facts at a committed network tick.
 */

#include "Horo/Network/NetworkDebugger.h"
#include "Horo/Network/ReplicationInterest.h"

namespace Horo::Network {
    /** @brief Independent replication groups. Any common bit matches, zero subscribes to nothing. */
    struct ReplicationGroupMask final {
        std::uint64_t bits{};
    };

    /** @brief Per-session permission for an exact object. Explicit inclusion is still subject to field conditions. */
    enum class InterestAccess : std::uint8_t {
        Denied,
        Eligible,
        Included,
        Count
    };

    /** @brief One recipient-specific object policy from the pinned cut. A missing permission defaults to denial. */
    struct InterestPolicyFact final {
        NetworkObjectId object;
        ReplicationRoleRevision revision; /**< Role publication used to compute this permission. */
        InterestAccess access{InterestAccess::Denied};
        ReplicationGroupMask groups{};
        bool alwaysRelevant{};
    };

    /** @brief Bounded, indexed union of spatial candidates and non-spatial subscriptions for one connection. */
    struct InterestPolicySnapshot final {
        InterestQuery cut;
        ReplicationGroupMask subscriptions;
        std::span<const InterestPolicyFact> facts; /**< Strictly increasing object slots, including every spatial candidate. */
    };

    /** @brief Canonical first matching reason after permission, independent of provider order and scheduling priority. */
    enum class InterestReason : std::uint8_t {
        Owner,
        Explicit,
        Always,
        Group,
        Spatial
    };

    /** @brief Object routing evidence. A match grants neither field visibility nor write authority. */
    struct InterestRoute final {
        ReplicationRoleBinding authority;
        InterestReason reason{};
        InterestQuery cut{}; /**< Exact recipient and world cut at which the policy admitted this object. */
    };

    /**
     * @brief Complete sorted selection borrowing caller storage. Failures never expose a partial set.
     * @details Keep the route storage alive and immutable through the last lookup or streaming filter.
     * Reusing any part of the scratch invalidates the result, even if the next selection fails or uses the same cut.
     * Route provenance guards against mixed cuts but cannot extend the lifetime of borrowed storage.
     */
    struct InterestPolicyResult final {
        InterestStatus status{InterestStatus::Invalid};
        InterestQuery cut{};
        std::span<const InterestRoute> routes{};

        /**
         * @brief Revalidate the route and apply the canonical field condition for the selected recipient.
         * @param current Current session, recipient, generation and tick.
         * @param authority Current authority publication for this object.
         * @param field Field from the binding's pinned schema.
         * @param record Spawn or update record being routed.
         * @param custom Exact registered condition evidence, only for custom fields.
         * @return False for an absent route or hidden field, typed failure for invalid or stale evidence.
         */
        [[nodiscard]] Result<bool> AllowsField(InterestQuery current, const ReplicationRoleBinding &authority,
                                               const ReplicationFieldDescriptor &field, ReplicationRecordKind record,
                                               std::optional<ReplicationCustomConditionEvidence> custom = std::nullopt) const;
    };

    /**
     * @brief Merge two sorted cuts in linear time without allocation. Denial wins over every relevance reason.
     * Owner, explicit inclusion, always-relevant, shared group and spatial membership are tested in that order.
     * Saturation defers the whole selection to the scheduler. No low-ID prefix or sender priority is published.
     * @param current Exact committed peer and world cut at the scheduler safe point.
     * @param spatial Complete interest collection for this cut, possibly empty.
     * @param policy Current per-recipient facts, including off-screen subscriptions.
     * @param authorities Current authority bindings in the same object order as the policy facts.
     * @param settings Validated project profile pinned to the scheduling generation.
     * @param scratch Independent caller storage for the profile's maximum relevant count. Read only through a successful result.
     * @param cancel Owner cancellation for this selection.
     * @param probe Optional owner-thread observation for a selected fact, published only after the entire cut succeeds.
     * @return Typed status and the complete read-only route set in stable object order.
     */
    [[nodiscard]] InterestPolicyResult ApplyInterestPolicy(InterestQuery current, const InterestResult &spatial,
                                                           const InterestPolicySnapshot &policy,
                                                           std::span<const ReplicationRoleBinding> authorities,
                                                           const NetworkProjectSettings &settings, std::span<InterestRoute> scratch,
                                                           std::stop_token cancel = {}, const NetworkObjectProbe *probe = nullptr) noexcept;
}  // namespace Horo::Network
