#pragma once

/** @file DecisionGraphDocumentFence.h @brief Revision identity of an open Decision graph. */

#include "Horo/Editor/EditorSurfaceIdentity.h"

#include <cstdint>

namespace Horo::Editor {
    /** @brief Exact revision held by a Decision document edit or outstanding close prompt. */
    struct DecisionGraphDocumentFence final {
        DocumentInstanceId instance;
        std::uint64_t revision{};
    };
}  // namespace Horo::Editor
