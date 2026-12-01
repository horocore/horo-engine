#pragma once

/** @file BehaviorTypeId.h @brief Persistent identity for a project-owned gameplay behavior type. */

#include "Horo/Foundation/Result.h"

#include <compare>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace Horo::Gameplay {
    /** @brief Maximum byte length of a project-owned behavior type identity. */
    inline constexpr std::size_t MaximumBehaviorTypeIdBytes = 160;

    /** @brief Stable persistent identity of one behavior implementation. */
    class BehaviorTypeId final {
    public:
        BehaviorTypeId() = default;

        /**
         * @brief Parses a namespaced behavior identity.
         * @param value Identifier using the `game.<module>.<behavior>` namespace.
         * @return Valid identity or a typed validation error.
         */
        [[nodiscard]] static Result<BehaviorTypeId> Parse(std::string_view value);

        /** @brief Returns the persistent identifier text. */
        [[nodiscard]] const std::string &Value() const noexcept;
        /** @brief Reports whether this value contains a parsed identity. */
        [[nodiscard]] bool IsValid() const noexcept;
        [[nodiscard]] auto operator<=>(const BehaviorTypeId &) const noexcept = default;

    private:
        explicit BehaviorTypeId(std::string value) : value_(std::move(value)) {}

        std::string value_;
    };
}  // namespace Horo::Gameplay
