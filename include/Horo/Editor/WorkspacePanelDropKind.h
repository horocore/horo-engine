#pragma once

/** @file WorkspacePanelDropKind.h @brief Shared value for dock placement intents and events. */

#include <cstdint>

namespace Horo::Editor {
    /** @brief Places a panel in a target tab stack or along one of its edges. */
    enum class WorkspacePanelDropKind : std::uint8_t {
        TabCenter,
        SplitLeft,
        SplitRight,
        SplitTop,
        SplitBottom,
    };
}  // namespace Horo::Editor
