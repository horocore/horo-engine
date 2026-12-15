#pragma once

/** @file SequenceWorkspaceDocument.h @brief Published Sequence source and transient workspace timeline. */

#include "Horo/Editor/SequenceDocument.h"

#include <memory>

namespace Horo::Editor {

    /** @brief Immutable source lease paired with the current transient timeline. */
    struct SequenceWorkspaceDocument {
        std::shared_ptr<const SequenceDocument> source;
        SequenceTimelineState timeline;
        std::filesystem::path path;
        SequenceHistory history;
        float autosaveElapsed{};

        /** @brief Retain dirty history on a conflict or unconfirmed replacement. */
        [[nodiscard]] Result<void> Save(const std::filesystem::path &root, DurableFileSystem &files) {
            if (!history.Dirty())
                return Result<void>::Success();
            auto next = std::make_shared<SequenceDocument>(*source);
            auto result = source->Save(root, path, files);
            timeline.conflict = result.HasError();
            if (timeline.conflict)
                return Result<void>::Failure(result.ErrorValue());
            next->revision = result.Value();
            source = std::move(next);
            history.MarkSaved(source);
            autosaveElapsed = 0;
            return Result<void>::Success();
        }
    };
}  // namespace Horo::Editor
