#pragma once

/** @file WorldLayerIdentity.h @brief Persistent and replicated layer references without control authority. */
#include "Horo/WorldStreaming/WorldLayerState.h"

#include <span>

namespace Horo::WorldStreaming {
    namespace Detail {
        struct WorldLayerInstanceIdTag;
    }

    /** @brief Stable instance identity allocated by the product, never derived from a runtime handle. */
    using WorldLayerInstanceId = Foundation::Detail::NonZeroId64<Detail::WorldLayerInstanceIdTag, WorldStreamingErrors::IdentityInvalid>;

    /** @brief Portable key shared by Save and Network. The authoring revision guards content replacement. */
    struct WorldLayerIdentity final {
        WorldPartitionId partition;
        StreamingLayerId layer;
        WorldLayerInstanceId instance;
        WorldAuthoringRevision content;
        [[nodiscard]] constexpr auto operator<=>(const WorldLayerIdentity &) const noexcept = default;
    };

    /** @brief Host-owned observation. The fence and owner remain local to the current mount. */
    struct WorldLayerInstance final {
        WorldLayerInstanceId instance;
        WorldAuthoringRevision content;
        WorldLayerStateRecord current;
        WorldLayerStateFence expected;
    };

    /** @brief Project one bounded batch from a pinned layer publication, without acquiring ownership.
     * @param instances Strictly ordered by layer then instance, with one publication per layer.
     * @param world Current mounted authority. @param lifecycle Current admission gate.
     * @param output Caller capacity. No entry changes unless every observation is valid.
     * @return Number written or typed admission failure.
     */
    [[nodiscard]] Result<std::size_t> ProjectWorldLayerIdentities(std::span<const WorldLayerInstance> instances,
                                                                  const StreamingRuntimeOwnerToken &world,
                                                                  WorldLayerStateAuthorityState lifecycle,
                                                                  std::span<WorldLayerIdentity> output);

    /** @brief Resolve a portable reference against current host evidence without transferring control.
     * @param identity Saved or replicated key. @param instance Candidate selected by the host.
     * @param world Current mounted authority. @param lifecycle Current admission gate.
     * @return Current local fence for a subsequent owner-checked operation or a typed rejection.
     */
    [[nodiscard]] Result<WorldLayerStateFence> ResolveWorldLayerIdentity(const WorldLayerIdentity &identity,
                                                                         const WorldLayerInstance &instance,
                                                                         const StreamingRuntimeOwnerToken &world,
                                                                         WorldLayerStateAuthorityState lifecycle);
}  // namespace Horo::WorldStreaming
