#pragma once

/** @file HoroScriptAuthoringConfig.h @brief Project-relative script-to-module authoring bindings. */

#include "editor/language/ScriptModuleSourceBinding.h"

#include <filesystem>
#include <vector>

namespace Horo::Editor::Language {
    /** @brief Loads bounded, optional script-language configuration from the canonical project root. */
    [[nodiscard]] Result<std::vector<ScriptModuleSourceBinding>> LoadScriptModuleSourceBindings(const std::filesystem::path &root);
}  // namespace Horo::Editor::Language
