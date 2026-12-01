#pragma once

/** @file InputMappingBindings.h @brief Shared lookup of the effective canonical binding inventory. */

#include "Horo/Runtime/Input.h"

#include <algorithm>

namespace Horo::Editor {
    /** @brief Borrows the profile's override for an action or that action's default inventory.
     * @param action Registered action. @param profile Active canonical profile.
     * @return Binding vector that remains valid until the originating action or profile is replaced.
     */
    [[nodiscard]] inline const std::vector<Input::InputBinding> &EffectiveInputBindings(const Input::ActionDescriptor &action,
                                                                                        const Input::InputBindingProfile &profile) {
        const auto overridden = std::ranges::find(profile.overrides, action.id, &Input::BindingOverride::action);
        return overridden == profile.overrides.end() ? action.defaultBindings : overridden->bindings;
    }
}  // namespace Horo::Editor
