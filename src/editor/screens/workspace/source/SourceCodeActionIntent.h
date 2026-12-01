#pragma once

/** @file SourceCodeActionIntent.h @brief Shared source action selection across preview and command routing. */

#include <cstddef>
#include <memory>

namespace Horo::Editor {
    struct SourceLanguageCodeActions;

    /** @brief Available decisions for a published source code action. */
    enum class SourceCodeActionDecision {
        Preview,
        Apply,
        Dismiss
    };

    /** @brief User decision on one published code action. */
    struct SourceCodeActionIntent final {
        std::shared_ptr<const SourceLanguageCodeActions> result;
        std::size_t index{};
        SourceCodeActionDecision decision{};
    };
}  // namespace Horo::Editor
