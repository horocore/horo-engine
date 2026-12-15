#pragma once

/** @file SequenceWorkspaceDocument.h @brief Published Sequence source and transient workspace timeline. */

#include "Horo/Editor/SequenceDocument.h"
#include "Horo/Editor/SourceDocumentErrors.h"

#include <memory>

namespace Horo::Editor {

    /** @brief Keep uncertain replacements distinct from retryable I/O and known external revisions. */
    inline const char *SequenceSaveMessage(const Error &error) noexcept {
        if (error.code.Value() == SourceDocumentErrors::SaveConflict.code.Value())
            return "workspace.sequence.conflict";
        if (error.code.Value() == SourceDocumentErrors::SaveOutcomeUnknown.code.Value())
            return "workspace.sequence.unconfirmed";
        return "workspace.sequence.save_failed";
    }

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
            if (result.HasError()) {
                const auto code = result.ErrorValue().code.Value();
                timeline.conflict = timeline.conflict || code == SourceDocumentErrors::SaveConflict.code.Value() ||
                                    code == SourceDocumentErrors::SaveOutcomeUnknown.code.Value();
                return Result<void>::Failure(result.ErrorValue());
            }
            timeline.conflict = false;
            next->revision = result.Value();
            source = std::move(next);
            history.MarkSaved(source);
            autosaveElapsed = 0;
            return Result<void>::Success();
        }
    };
}  // namespace Horo::Editor
