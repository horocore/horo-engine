#pragma once

/** @file SequenceWorkspaceDocument.h @brief Published Sequence source and transient workspace timeline. */

#include "Horo/Editor/SequenceTimelineState.h"

#include <memory>

namespace Horo::Editor {
    struct SequenceDocument;

    /** @brief Immutable source lease paired with the current transient timeline. */
    struct SequenceWorkspaceDocument {
        std::shared_ptr<const SequenceDocument> source;
        SequenceTimelineState timeline;
    };
}  // namespace Horo::Editor
