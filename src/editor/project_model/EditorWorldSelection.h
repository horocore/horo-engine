#pragma once

/** @file EditorWorldSelection.h @brief Editor notification adapter for page-aware selection. */

#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/WorldDocumentTypes.h"
#include "Horo/Foundation/Result.h"

#include <optional>
#include <span>
#include <stop_token>

namespace Horo::WorldStreaming {
    struct WorldAuthoringObjectAddress;
}

namespace Horo::Editor {
    class PartitionedWorldWorkspace;

    /** @brief Post-commit notification from the page-aware document selection authority. */
    struct WorldSelectionChangedEvent final {
        static constexpr auto HoroEventTypeName = "WorldSelectionChangedEvent";
        WorldDocumentFence fence;
    };

    /** @brief Selects page-scoped objects and publishes a notification after a changed commit.
     * @param world Authoritative world document.
     * @param events Borrowed editor session bus.
     * @param objects Distinct authored page-scoped addresses.
     * @param primary Optional selected member.
     * @param expected Exact world publication.
     * @param cancellation Cancellation fence.
     * @return Committed document lease or typed rejection.
     */
    [[nodiscard]] Result<PartitionedWorldSnapshotLease> PublishWorldSelection(
        PartitionedWorldWorkspace &world, EditorDataBus &events, std::span<const WorldStreaming::WorldAuthoringObjectAddress> objects,
        const std::optional<WorldStreaming::WorldAuthoringObjectAddress> &primary, const WorldDocumentFence &expected,
        std::stop_token cancellation = {});
}  // namespace Horo::Editor
