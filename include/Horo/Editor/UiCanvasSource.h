#pragma once

/** @file UiCanvasSource.h @brief Shared authored Canvas source limits and errors. */

#include "Horo/Foundation/ErrorCode.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace Horo::Editor {
    inline constexpr std::string_view UiCanvasDocumentExtension = ".uicanvas";
    inline constexpr std::uint32_t UiCanvasDocumentFormatVersion = 2;
    inline constexpr std::size_t MaximumUiCanvasDocumentBytes = 64ULL * 1024ULL * 1024ULL;

    namespace UiCanvasDocumentErrors {
        extern const ErrorCodeDescriptor InvalidPath;
        extern const ErrorCodeDescriptor Missing;
        extern const ErrorCodeDescriptor ReadFailed;
        extern const ErrorCodeDescriptor Malformed;
        extern const ErrorCodeDescriptor UnsupportedVersion;
        extern const ErrorCodeDescriptor InvalidDocument;
        extern const ErrorCodeDescriptor WriteFailed;
        extern const ErrorCodeDescriptor Conflict;
        extern const ErrorCodeDescriptor DirtyDocument;
        extern const ErrorCodeDescriptor Closed;
        extern const ErrorCodeDescriptor StateExhausted;
    }  // namespace UiCanvasDocumentErrors
}  // namespace Horo::Editor
