#include "EditorWorldSelection.h"

#include "Horo/Editor/PartitionedWorldWorkspace.h"

namespace Horo::Editor {
    /** @copydoc PublishWorldSelection */
    Result<PartitionedWorldSnapshotLease> PublishWorldSelection(PartitionedWorldWorkspace &world, EditorDataBus &events,
                                                                const std::span<const WorldStreaming::WorldAuthoringObjectAddress> objects,
                                                                const std::optional<WorldStreaming::WorldAuthoringObjectAddress> &primary,
                                                                const WorldDocumentFence &expected, const std::stop_token cancellation) {
        // Publication can release the snapshot backing a borrowed input fence.
        const WorldDocumentFence submittedFence = expected;
        auto result = world.SetSelection(objects, primary, submittedFence, cancellation);
        if (result.HasValue() && result.Value()->fence != submittedFence)
            events.Publish(WorldSelectionChangedEvent{result.Value()->fence});
        return result;
    }
}  // namespace Horo::Editor
