#pragma once
/** @file ReplicationInspection.h
 * @brief Bounded read-only inspection of a recipient's already authorized object set.
 */
#include "Horo/Network/InterestPolicy.h"
#include "Horo/Network/ReplicationDormancy.h"
#include "Horo/Network/ReplicationStateCodec.h"

#include <optional>
#include <span>

namespace Horo::Network {
    /** @brief Host-owned routing evidence borrowed for a single owner safe point. No payload is copied. */
    struct ReplicationInspectionTarget final {
        ReplicationRoleBinding binding;
        ReplicationGroupMask groups;
        std::optional<ReplicationFrequency> cadence;
        const ReplicationCapturedState *latest{};          /**< Optional committed capture pinned through the call. */
        const ReplicationAcknowledgedBaseline *baseline{}; /**< Optional selected baseline for this exact recipient and role. */
    };

    /**
     * @brief Stage one requested page from the current immutable world mapping. Publish through NetworkDebugger afterward.
     * @param debugger Owner-thread diagnostic collector.
     * @param source Exact debugger identity cached at activation.
     * @param world Pinned current mapping. No scene entity or gameplay state is read.
     * @param recipient Exact peer whose authorized routes are being inspected.
     * @param relevant Complete recipient-specific selection in increasing object slot order. Inspects at most 32 entries.
     * @param descriptors Optional pinned descriptor registry. Missing or incompatible schemas retain only raw mapping metadata.
     * @return False for stale or incoherent page evidence. No partial page is published.
     */
    [[nodiscard]] bool InspectReplicationObjects(NetworkDebugger &debugger, const NetworkDiagnosticSource &source,
                                                 const ReplicationWorldReadLease &world, NetworkPeerId recipient,
                                                 std::span<const ReplicationInspectionTarget> relevant,
                                                 const ReplicationDescriptorSnapshot *descriptors = nullptr);
}  // namespace Horo::Network
