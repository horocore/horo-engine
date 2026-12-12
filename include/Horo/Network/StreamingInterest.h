#pragma once

/**
 * @file StreamingInterest.h
 * @brief Optional read-only intersection of admitted network routes and current cell readiness.
 */

#include "Horo/Network/InterestPolicy.h"
#include "Horo/Network/ReplicationWorldLifecycle.h"
#include "Horo/Runtime/Scene/SceneStructuralParticipant.h"
#include "Horo/WorldStreaming/NetworkStreamingAuthority.h"

namespace Horo::Network {
    /** @brief Committed authority location. An absent source explicitly marks a global occurrence. */
    struct StreamingObjectLocation final {
        NetworkObjectId object;
        std::optional<WorldStreaming::StreamingFence> source;
    };

    /** @brief Borrowed, immutable per-recipient evidence from one host-admitted world cut. */
    struct StreamingInterestView final {
        InterestQuery cut;
        WorldStreaming::StreamingRuntimeOwnerToken authority;
        WorldStreaming::NetworkStreamingPeerSessionId peer;                        /**< Host-bound to cut.recipient for this admission. */
        std::span<const StreamingObjectLocation> locations;                        /**< One row per baseline route in the same order. */
        std::span<const WorldStreaming::NetworkStreamingCommandSequence> expected; /**< Current server intent per route, zero if absent. */
        WorldStreaming::NetworkStreamingAuthorityLifecycle lifecycle{WorldStreaming::NetworkStreamingAuthorityLifecycle::Closed};
        std::span<const WorldStreaming::NetworkStreamingAuthorityRecord> cells; /**< Admitted peer snapshot in canonical cell order. */
        std::uint64_t mappingRevision{}; /**< Authority mapping revision pinned when the location projection was built. */
    };

    /**
     * @brief Filters an existing permission-checked route set without granting new relevance.
     * @param baseline Complete sorted ordinary routes. Required lifecycle traffic uses its reserved path separately.
     * @param mapping Exact authority NetworkFlush pin for this tick and the revision captured by the view.
     * @param view Call-scoped server locations and authenticated client readiness for this recipient.
     * @param settings Network profile supplying hard route and work limits.
     * @param scratch Independent caller storage for the output. Read only through a successful result.
     * @param cancel Owner cancellation checked during traversal.
     * @return Stable subsequence of baseline routes, or a typed failure with no published prefix.
     * @details A missing, pending, released or outdated cell suppresses dependent routes. Server and peer
     * epochs are never compared. Hosts without streaming continue consuming the ordinary baseline.
     */
    [[nodiscard]] InterestPolicyResult FilterStreamingInterest(const InterestPolicyResult &baseline,
                                                               const ReplicationWorldCaptureRead &mapping,
                                                               const StreamingInterestView &view, const NetworkProjectSettings &settings,
                                                               std::span<InterestRoute> scratch, std::stop_token cancel = {});

    /** @brief Complete authority inventory at the detached Scene destruction safe point. */
    struct StreamingCellRetirement final {
        WorldStreaming::StreamingFence source; /**< Exact retiring authority cell attempt. */
        std::uint64_t mappingRevision{};
        std::span<const StreamingObjectLocation> locations; /**< Every live mapping in ascending slot order after handoffs. */
        std::span<const Runtime::EntityRef> destroyed;      /**< All mapped Scene occurrences being removed, in Scene order. */
    };

    /**
     * @brief Reserves mapping retirement in the existing aggregate Scene transaction.
     * @param world Authority mapping owner, borrowed only during preparation.
     * @param work CommitDeferredLifecycleChanges request. Cancel it if the pinned source or handoff evidence changes.
     * @param retirement Exact local source fence, complete post-handoff locations and mapped destruction set.
     * @param scratch Caller-owned workspace for at least the number of mapped removals.
     * @return Detached mapping candidate, or typed failure preserving all live associations.
     * @pre Call for a non-empty mapped removal set. Publish through the same Scene transaction that destroys the entities.
     * @details The host pins the ownership projection until validation. Neither peer readiness nor loss of
     * interest retires a mapping. The existing replication owner retains generation tombstones.
     */
    [[nodiscard]] Result<std::unique_ptr<Runtime::SceneStructuralCandidate>> PrepareStreamingRetirement(
        const ReplicationWorldLifecycle &world, const ReplicationWorldWorkRequest &work, const StreamingCellRetirement &retirement,
        std::span<NetworkObjectId> scratch);
}  // namespace Horo::Network
