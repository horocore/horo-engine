#pragma once

/** @file WorkspaceDocumentErrors.h @brief Shared diagnostics for workspace document requests. */

#include "Horo/Foundation/ErrorCode.h"

namespace Horo::Editor::WorkspaceDocumentErrors {
    extern const ErrorCodeDescriptor DirtyDocument;   /**< The document has unsaved changes and close was not confirmed. */
    extern const ErrorCodeDescriptor DocumentUnknown; /**< The requested document instance is not open in the host. */
}  // namespace Horo::Editor::WorkspaceDocumentErrors
