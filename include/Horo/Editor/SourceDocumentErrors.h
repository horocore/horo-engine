#pragma once

/** @file SourceDocumentErrors.h @brief Source document error descriptors. */

#include "Horo/Foundation/ErrorCode.h"

namespace Horo::Editor {
    namespace SourceDocumentErrors {
        extern const ErrorCodeDescriptor Invalid;
        extern const ErrorCodeDescriptor TooLarge;
        extern const ErrorCodeDescriptor Binary;
        extern const ErrorCodeDescriptor Encoding;
        extern const ErrorCodeDescriptor Removed;
        extern const ErrorCodeDescriptor ReadFailed;
        extern const ErrorCodeDescriptor DiskChanged;
        extern const ErrorCodeDescriptor Stale;
        extern const ErrorCodeDescriptor Closed;
        extern const ErrorCodeDescriptor WrongThread;
        extern const ErrorCodeDescriptor Cancelled;
        extern const ErrorCodeDescriptor SaveConflict;
        extern const ErrorCodeDescriptor SaveOutcomeUnknown;
        extern const ErrorCodeDescriptor Busy;
    }  // namespace SourceDocumentErrors
}  // namespace Horo::Editor
