#pragma once

/** @file InputMappingIdentity.h @brief Shared registration and localization for Input Mapping entry points. */

#include "Horo/Editor/Localization/LocalizedGui.h"

#include <string_view>

namespace Horo::Editor {
    inline constexpr std::string_view kInputMappingPanelId{"horo.input_mapping"};
    inline constexpr GuiLocalizationScope kInputMappingTextScope{"workspace.input_mapping"};
}  // namespace Horo::Editor
