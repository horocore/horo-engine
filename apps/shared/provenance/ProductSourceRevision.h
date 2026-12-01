#pragma once

/** @file ProductSourceRevision.h @brief Source provenance embedded in the native hosts. */

namespace Horo::Application::Internal {
    /** @brief Returns the build's source revision as a null-terminated string with static lifetime. */
    [[nodiscard]] const char *ProductSourceRevision() noexcept;
}  // namespace Horo::Application::Internal
