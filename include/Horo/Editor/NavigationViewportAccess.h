#pragma once

/** @file NavigationViewportAccess.h @brief Host-bound Navigation viewport callbacks. */

#include "Horo/Foundation/Result.h"

#include <filesystem>
#include <functional>
#include <memory>

namespace Horo::Editor {
    class NavigationViewportSnapshot;

    /** @brief Owner-lane viewport read capability which outlives attachment.
     * @details Preparation schedules bounded source and cook reads on the existing owner. Query copies shared
     * ownership of the detached geometry. The host retains bake submission and cancellation authority.
     */
    struct NavigationViewportAccess final {
        std::function<Result<void>(const std::filesystem::path &)> prepare;
        std::function<std::shared_ptr<const NavigationViewportSnapshot>(const std::filesystem::path &)> query;
    };
}  // namespace Horo::Editor
