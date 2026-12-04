#include "Horo/Editor/UiCanvasSource.h"

namespace Horo::Editor {
    namespace {
        const ErrorDomainId UiCanvasDocumentDomain{"horo.editor.ui_canvas_document"};
    }  // namespace

    namespace UiCanvasDocumentErrors {
        const ErrorCodeDescriptor InvalidPath{UiCanvasDocumentDomain,
                                              ErrorCode{"editor.ui_canvas_document.path_invalid"},
                                              ErrorSeverity::Error,
                                              "The UI Canvas path is invalid.",
                                              "Use an absolute project-contained .uicanvas file.",
                                              false,
                                              true};
        const ErrorCodeDescriptor Missing{UiCanvasDocumentDomain,
                                          ErrorCode{"editor.ui_canvas_document.missing"},
                                          ErrorSeverity::Error,
                                          "The UI Canvas source file is missing.",
                                          "Restore the file before opening it.",
                                          true,
                                          true};
        const ErrorCodeDescriptor ReadFailed{UiCanvasDocumentDomain,
                                             ErrorCode{"editor.ui_canvas_document.read_failed"},
                                             ErrorSeverity::Error,
                                             "The UI Canvas source file could not be read.",
                                             "Check the file and project permissions.",
                                             true,
                                             true};
        const ErrorCodeDescriptor Malformed{UiCanvasDocumentDomain,
                                            ErrorCode{"editor.ui_canvas_document.malformed"},
                                            ErrorSeverity::Error,
                                            "The UI Canvas source is malformed.",
                                            "Repair the file or restore a valid authored revision.",
                                            false,
                                            true};
        const ErrorCodeDescriptor UnsupportedVersion{UiCanvasDocumentDomain,
                                                     ErrorCode{"editor.ui_canvas_document.version_unsupported"},
                                                     ErrorSeverity::Error,
                                                     "The UI Canvas source uses a newer format.",
                                                     "Open the project with an editor that supports this authored format.",
                                                     false,
                                                     true};
        const ErrorCodeDescriptor InvalidDocument{UiCanvasDocumentDomain,
                                                  ErrorCode{"editor.ui_canvas_document.invalid"},
                                                  ErrorSeverity::Error,
                                                  "The UI Canvas authored document is invalid.",
                                                  "Fix the canvas identity, mode, resolution, or dependency values.",
                                                  false,
                                                  true};
        const ErrorCodeDescriptor WriteFailed{UiCanvasDocumentDomain,
                                              ErrorCode{"editor.ui_canvas_document.write_failed"},
                                              ErrorSeverity::Error,
                                              "The UI Canvas source could not be saved.",
                                              "Check the project filesystem and try again.",
                                              true,
                                              true};
        const ErrorCodeDescriptor Conflict{UiCanvasDocumentDomain,
                                           ErrorCode{"editor.ui_canvas_document.conflict"},
                                           ErrorSeverity::Warning,
                                           "The UI Canvas source changed outside the editor.",
                                           "Reload, compare, or explicitly overwrite the external revision.",
                                           false,
                                           true};
        const ErrorCodeDescriptor DirtyDocument{UiCanvasDocumentDomain,
                                                ErrorCode{"editor.ui_canvas_document.dirty"},
                                                ErrorSeverity::Warning,
                                                "The UI Canvas has unsaved changes.",
                                                "Save or explicitly discard the changes.",
                                                false,
                                                true};
        const ErrorCodeDescriptor Closed{UiCanvasDocumentDomain,
                                         ErrorCode{"editor.ui_canvas_document.closed"},
                                         ErrorSeverity::Error,
                                         "The UI Canvas document session is closed.",
                                         "Open a new document session before editing.",
                                         false,
                                         true};
        const ErrorCodeDescriptor StateExhausted{UiCanvasDocumentDomain,
                                                 ErrorCode{"editor.ui_canvas_document.state_exhausted"},
                                                 ErrorSeverity::Critical,
                                                 "The UI Canvas state revision is exhausted.",
                                                 "Close and reopen the project before editing further.",
                                                 true,
                                                 false};
    }  // namespace UiCanvasDocumentErrors
}  // namespace Horo::Editor
