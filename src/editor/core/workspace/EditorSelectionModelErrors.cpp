#include "EditorSelectionModelErrors.h"

namespace Horo::Editor {
    namespace {
        const ErrorDomainId SelectionDomain{"horo.editor.selection"};
    }

    namespace SelectionErrors {
        const ErrorCodeDescriptor InvalidPrimary{
            .domain = SelectionDomain,
            .code = ErrorCode{"editor.selection.invalid_primary"},
            .defaultSeverity = ErrorSeverity::Error,
            .summary = "Primary selection is invalid.",
            .remediationHint = "Choose the primary object from the selected object set.",
            .retryable = false,
            .userActionable = true,
        };
        const ErrorCodeDescriptor ObjectNotFound{
            .domain = SelectionDomain,
            .code = ErrorCode{"editor.selection.object_not_found"},
            .defaultSeverity = ErrorSeverity::Error,
            .summary = "Selected scene object was not found.",
            .remediationHint = "Refresh selection from the active document.",
            .retryable = false,
            .userActionable = true,
        };
    }  // namespace SelectionErrors

}  // namespace Horo::Editor
