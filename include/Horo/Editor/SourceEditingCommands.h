#pragma once

/** @file SourceEditingCommands.h @brief Submission of a source plan through the owning document service. */

#include "Horo/Editor/SourceEditingCommand.h"
#include "Horo/Editor/SourceEditingPublication.h"
#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Foundation/Result.h"

namespace Horo::Editor {
    class SourceDocumentService;

    /** @brief Applies a typed source command through the sole document/history authority.
     * @param documents Project-scoped source owner. @param command Owning revision-fenced edit or replay request.
     * @param cancellation Cooperative observer. @return Complete publication or preserved document-domain failure.
     */
    [[nodiscard]] Result<SourceEditingPublication> SubmitSourceEditingCommand(SourceDocumentService &documents,
                                                                              const SourceEditingCommand &command,
                                                                              CancellationToken cancellation = {});
}  // namespace Horo::Editor
