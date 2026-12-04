#pragma once

/** @file SourceSaveRequest.h @brief Revision-fenced source save intent. */

#include "Horo/Editor/EditorSurfaceIdentity.h"

#include <cstdint>
#include <optional>
#include <string>

namespace Horo::Editor {
    /** @brief Revision-fenced save intent; explicit overwrite consent is tied to exact observed disk bytes. */
    struct SourceSaveRequest final {
        DocumentInstanceId instance;
        std::uint64_t expectedRevision{};
        std::optional<std::string> approvedDiskBytes; /**< Empty optional compares the original disk base. */
    };
}  // namespace Horo::Editor
