#pragma once

/** @file WorldSourceEdit.h
 * @brief Revision-fenced authored streaming source values shared by viewport and workspace.
 */

#include "Horo/Editor/WorldDocumentTypes.h"
#include "Horo/WorldStreaming/StreamingDesiredState.h"
#include "Horo/WorldStreaming/StreamingSourceRange.h"

#include <array>
#include <optional>

namespace Horo::Editor {
    /** @brief Authored relevance volume; runtime owner tokens are deliberately absent. */
    struct PartitionedWorldSource final {
        WorldStreaming::StreamingSourceId id;
        WorldStreaming::StreamingSourceRevision revision;
        WorldStreaming::StreamingSourceShape shape;
        WorldStreaming::StreamingSourceIntent intent{WorldStreaming::StreamingSourceIntent::Gameplay};
        WorldStreaming::StreamingDesiredResidency target{WorldStreaming::StreamingDesiredResidency::Loaded};
        WorldStreaming::StreamingSourcePriority priority;
        std::array<float, 3> debugColor{0.2F, 0.7F, 1.0F}; /**< Linear display color, each component in [0,1]. */
        [[nodiscard]] bool operator==(const PartitionedWorldSource &) const = default;
    };

    /** @brief One atomic source insert/replace/remove command against the exact document publication. */
    struct WorldSourceEdit final {
        WorldDocumentFence expected;
        WorldStreaming::StreamingSourceId source;
        std::optional<PartitionedWorldSource> value; /**< Empty removes; present values keep the exact source ID. */
    };
}  // namespace Horo::Editor
