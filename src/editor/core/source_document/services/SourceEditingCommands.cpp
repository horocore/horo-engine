#include "Horo/Editor/SourceEditingCommands.h"

#include "Horo/Editor/SourceDocumentService.h"

#include <utility>

namespace Horo::Editor {
    /** @copydoc SubmitSourceEditingCommand */
    Result<SourceEditingPublication> SubmitSourceEditingCommand(SourceDocumentService &documents, const SourceEditingCommand &command,
                                                                const CancellationToken cancellation) {
        SourceDocumentSnapshot snapshot;
        std::optional<SourceEditingView> restoration;
        DocumentInstanceId instance;
        if (const auto *edit = std::get_if<SourceEditSubmission>(&command)) {
            instance = edit->instance;
            auto result = documents.Edit(instance, edit->plan.Edit(), cancellation);
            if (result.HasError())
                return Result<SourceEditingPublication>::Failure(result.ErrorValue());
            snapshot = std::move(result).Value();
            if (snapshot.Revision() != edit->plan.revision)
                restoration = edit->plan.after;
        } else {
            const auto &history = std::get<SourceHistoryRequest>(command);
            instance = history.instance;
            auto result = history.direction == SourceHistoryDirection::Undo
                              ? documents.Undo(instance, history.expectedRevision, cancellation)
                              : documents.Redo(instance, history.expectedRevision, cancellation);
            if (result.HasError())
                return Result<SourceEditingPublication>::Failure(result.ErrorValue());
            snapshot = result.Value().snapshot;
            restoration = result.Value().view;
        }
        const auto history = documents.History(instance);
        if (history.HasError())
            return Result<SourceEditingPublication>::Failure(history.ErrorValue());
        return Result<SourceEditingPublication>::Success({std::move(snapshot), restoration, history.Value()});
    }
}  // namespace Horo::Editor
