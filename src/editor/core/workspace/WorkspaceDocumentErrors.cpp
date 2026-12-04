#include "Horo/Editor/WorkspaceDocumentErrors.h"

namespace Horo::Editor::WorkspaceDocumentErrors {
    namespace {
        const ErrorDomainId WorkspaceDocumentDomain{"horo.editor.workspace_document"};
    }

    const ErrorCodeDescriptor DirtyDocument{
        .domain = WorkspaceDocumentDomain,
        .code = ErrorCode{"editor.workspace_document.dirty"},
        .defaultSeverity = ErrorSeverity::Warning,
        .summary = "The workspace document has unsaved changes.",
        .remediationHint = "Save the document or explicitly discard its changes before closing the tab.",
        .retryable = false,
        .userActionable = true,
    };
    const ErrorCodeDescriptor DocumentUnknown{
        .domain = WorkspaceDocumentDomain,
        .code = ErrorCode{"editor.workspace_document.unknown"},
        .defaultSeverity = ErrorSeverity::Error,
        .summary = "The requested workspace document is not open.",
        .remediationHint = "Refresh the workspace tabs and retry the operation.",
        .retryable = false,
        .userActionable = true,
    };
}  // namespace Horo::Editor::WorkspaceDocumentErrors
