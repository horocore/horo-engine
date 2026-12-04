#include "Horo/Editor/WorldDocumentFence.h"

namespace Horo::Editor::WorldDocumentErrors {
    const ErrorCodeDescriptor Invalid{.domain = ErrorDomainId{"horo.editor.world_document"},
                                      .code = ErrorCode{"world_document.invalid"},
                                      .defaultSeverity = ErrorSeverity::Error,
                                      .summary = "World document input is invalid."};
    const ErrorCodeDescriptor Unsupported{.domain = ErrorDomainId{"horo.editor.world_document"},
                                          .code = ErrorCode{"world_document.unsupported"},
                                          .defaultSeverity = ErrorSeverity::Error,
                                          .summary = "World document operation is unsupported."};
    const ErrorCodeDescriptor Conflict{.domain = ErrorDomainId{"horo.editor.world_document"},
                                       .code = ErrorCode{"world_document.conflict"},
                                       .defaultSeverity = ErrorSeverity::Error,
                                       .summary = "World document identities or memberships conflict."};
    const ErrorCodeDescriptor Capacity{.domain = ErrorDomainId{"horo.editor.world_document"},
                                       .code = ErrorCode{"world_document.capacity"},
                                       .defaultSeverity = ErrorSeverity::Error,
                                       .summary = "World document metadata exceeds its bounded capacity."};
    const ErrorCodeDescriptor Lifecycle{.domain = ErrorDomainId{"horo.editor.world_document"},
                                        .code = ErrorCode{"world_document.lifecycle"},
                                        .defaultSeverity = ErrorSeverity::Error,
                                        .summary = "World document owner is unavailable."};
    const ErrorCodeDescriptor Stale{.domain = ErrorDomainId{"horo.editor.world_document"},
                                    .code = ErrorCode{"world_document.stale"},
                                    .defaultSeverity = ErrorSeverity::Error,
                                    .summary = "World document fence no longer names the current publication."};
    const ErrorCodeDescriptor Cancelled{.domain = ErrorDomainId{"horo.editor.world_document"},
                                        .code = ErrorCode{"world_document.cancelled"},
                                        .defaultSeverity = ErrorSeverity::Error,
                                        .summary = "World document operation was cancelled before publication."};
    const ErrorCodeDescriptor WrongThread{.domain = ErrorDomainId{"horo.editor.world_document"},
                                          .code = ErrorCode{"world_document.wrong_thread"},
                                          .defaultSeverity = ErrorSeverity::Error,
                                          .summary = "World document operations require their owner thread."};
    const ErrorCodeDescriptor Exhausted{.domain = ErrorDomainId{"horo.editor.world_document"},
                                        .code = ErrorCode{"world_document.exhausted"},
                                        .defaultSeverity = ErrorSeverity::Error,
                                        .summary = "World document generation or revision is exhausted."};
    const ErrorCodeDescriptor Dirty{.domain = ErrorDomainId{"horo.editor.world_document"},
                                    .code = ErrorCode{"world_document.dirty"},
                                    .defaultSeverity = ErrorSeverity::Error,
                                    .summary = "Dirty world metadata requires an explicit discard decision."};
}  // namespace Horo::Editor::WorldDocumentErrors
