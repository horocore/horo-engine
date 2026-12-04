#pragma once

/** @file ScriptModuleSourceBinding.h @brief Project-relative source bindings to selected script modules. */

#include "Horo/Editor/EditorSurfaceIdentity.h"

#include <span>
#include <string>

namespace Horo::Editor::Language {
    /** @brief An exact source identity and two identifiers resolved by the current host. */
    struct ScriptModuleSourceBinding final {
        SourceDocumentId source;
        std::string package;
        std::string module;
    };

    /** @brief Finds the selected module for one source.
     * @param bindings Validated bindings sorted by source identity.
     * @param source Exact project-relative source identity.
     * @return Borrowed binding from the input span, or null when the source has no binding.
     */
    [[nodiscard]] const ScriptModuleSourceBinding *FindScriptModuleSourceBinding(std::span<const ScriptModuleSourceBinding> bindings,
                                                                                 const SourceDocumentId &source) noexcept;
}  // namespace Horo::Editor::Language
