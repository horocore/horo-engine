#pragma once

/** @file XRBindingValidation.h @brief Shared identity checks for binding resolution and Input projection. */
#include "Horo/Foundation/Utf8.h"
#include "Horo/XR/XRActionBindings.h"

#include <algorithm>

namespace Horo::XR::BindingInternal {
    /** @brief Counts distinct identities at schema admission and again for independently supplied plans. */
    template <typename Id, std::size_t Capacity> class IdentityBudget final {
    public:
        /** @brief Repeated IDs consume no additional slots. */
        [[nodiscard]] bool Admit(const Id id) noexcept {
            const auto used = std::span{ids_}.first(count_);
            if (std::ranges::find(used, id) != used.end())
                return true;
            if (count_ == Capacity)
                return false;
            ids_[count_++] = id;
            return true;
        }

    private:
        std::array<Id, Capacity> ids_{};
        std::size_t count_{};
    };

    using SetBudget = IdentityBudget<XRActionSetId, XRActionBindingLimits::MaximumSets>;
    using ProfileBudget = IdentityBudget<XRInteractionProfileId, XRActionBindingLimits::MaximumProfiles>;

    /** @brief A generic fallback can address the same physical control as a direct profile. */
    [[nodiscard]] inline bool Conflicts(const std::span<const XRResolvedActionBinding> prior,
                                        const XRResolvedActionBinding &binding) noexcept {
        return std::ranges::any_of(prior, [&](const auto &other) {
            return other.context == binding.context && other.role == binding.role && other.control == binding.control;
        });
    }

    /** @brief Bounds both names before comparing or copying a resolved schema. */
    [[nodiscard]] inline bool ValidNames(const Input::ActionId &action, const Input::InputContextId &context) noexcept {
        return action.IsValid() && context.IsValid() && action.Value().size() <= XRActionBindingLimits::MaximumNameBytes &&
               context.Value().size() <= XRActionBindingLimits::MaximumNameBytes && IsValidUtf8ScalarSequence(action.Value()) &&
               IsValidUtf8ScalarSequence(context.Value());
    }

    /** @brief Checks whether the role can own a controller action. */
    [[nodiscard]] constexpr bool Controller(const XRTrackedDeviceRole role) noexcept {
        return role == XRTrackedDeviceRole::LeftController || role == XRTrackedDeviceRole::RightController;
    }
}  // namespace Horo::XR::BindingInternal
