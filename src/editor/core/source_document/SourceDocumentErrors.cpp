#include "Horo/Editor/SourceDocumentErrors.h"

namespace Horo::Editor {
    namespace {
        /** @brief Defines stable source-document errors without path or buffer disclosure. */
        ErrorCodeDescriptor Descriptor(const char *code, const char *summary) {
            return {.domain = ErrorDomainId{"horo.editor.source_document"},
                    .code = ErrorCode{code},
                    .defaultSeverity = ErrorSeverity::Error,
                    .summary = summary};
        }
    }  // namespace

    namespace SourceDocumentErrors {
        const ErrorCodeDescriptor Invalid = Descriptor("editor.source_document.invalid", "Invalid source document request or path.");
        const ErrorCodeDescriptor TooLarge = Descriptor("editor.source_document.too_large", "Source document reservation exceeded.");
        const ErrorCodeDescriptor Binary = Descriptor("editor.source_document.binary", "Binary content is not editable source text.");
        const ErrorCodeDescriptor Encoding = Descriptor("editor.source_document.encoding", "Source text is not canonical UTF-8.");
        const ErrorCodeDescriptor Removed = Descriptor("editor.source_document.removed", "The source file was removed.");
        const ErrorCodeDescriptor ReadFailed = Descriptor("editor.source_document.read_failed", "The source file could not be read.");
        const ErrorCodeDescriptor DiskChanged = Descriptor("editor.source_document.disk_changed", "Source changed during bounded loading.");
        const ErrorCodeDescriptor Stale = Descriptor("editor.source_document.stale", "Source session or revision is stale.");
        const ErrorCodeDescriptor Closed = Descriptor("editor.source_document.closed", "Source document owner is closed.");
        const ErrorCodeDescriptor WrongThread =
            Descriptor("editor.source_document.wrong_thread", "Source owner called from another thread.");
        const ErrorCodeDescriptor Cancelled = Descriptor("editor.source_document.cancelled", "Source document work was cancelled.");
        const ErrorCodeDescriptor SaveConflict =
            Descriptor("editor.source_document.save_conflict", "Disk changed; explicit overwrite approval is required.");
        const ErrorCodeDescriptor SaveOutcomeUnknown =
            Descriptor("editor.source_document.save_outcome_unknown", "Source replacement is visible but durability is unconfirmed.");
        const ErrorCodeDescriptor Busy = Descriptor("editor.source_document.busy", "Source publication is in progress.");
    }  // namespace SourceDocumentErrors
}  // namespace Horo::Editor
