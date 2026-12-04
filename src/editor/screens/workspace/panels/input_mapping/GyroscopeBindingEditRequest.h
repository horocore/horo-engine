#pragma once

/** @file GyroscopeBindingEditRequest.h @brief Value contract for editing one canonical gyroscope binding. */

#include "Horo/Runtime/Input.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace Horo::Editor {
    /** @brief Optional exact binding replacement; absence in a request means append without replacing peers. */
    struct GyroscopeBindingReplacement final {
        std::size_t index{};
        Input::InputBinding expected;
    };

    /** @brief Owned user intent for one revision-fenced gyro creation/edit modal. */
    struct GyroscopeBindingEditRequest final {
        Input::ActionId action;
        std::uint64_t configurationRevision{};
        std::optional<GyroscopeBindingReplacement> replacement;
    };
}  // namespace Horo::Editor
