#pragma once

/** @file SourceLanguageRequestKind.h @brief Source language operation selected by a caller. */

#include <cstdint>

namespace Horo::Editor {
    /** @brief Language work admitted by the workspace, independent of the transport. */
    enum class SourceLanguageRequestKind : std::uint8_t {
        Diagnostics,
        Completion,
        Hover,
        Definition,
        References,
        Symbols,
        CodeActions
    };
}  // namespace Horo::Editor
