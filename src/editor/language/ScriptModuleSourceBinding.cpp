#include "ScriptModuleSourceBinding.h"

#include <algorithm>

namespace Horo::Editor::Language {
    /** @copydoc FindScriptModuleSourceBinding */
    const ScriptModuleSourceBinding *FindScriptModuleSourceBinding(const std::span<const ScriptModuleSourceBinding> bindings,
                                                                   const SourceDocumentId &source) noexcept {
        const auto found = std::ranges::lower_bound(bindings, source, {}, &ScriptModuleSourceBinding::source);
        return found != bindings.end() && found->source == source ? &*found : nullptr;
    }
}  // namespace Horo::Editor::Language
