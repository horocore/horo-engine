#pragma once

/** @file ComponentTypeId.h @brief Persistent identity for a project-owned gameplay component type. */

#include "Horo/Foundation/Result.h"

#include <compare>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace Horo::Gameplay {
    /** @brief Maximum byte length of a project-owned component type identity. */
    inline constexpr std::size_t MaximumComponentTypeIdBytes = 160;

    /** @brief Stable persistent identity of one project-owned component type. */
    class ComponentTypeId final {
    public:
        ComponentTypeId() = default;

        /**
         * @brief Parses a project-namespaced component identity.
         * @param value Identifier using the `game.<module>.<component>` namespace.
         * @return Valid identity or a typed validation error.
         */
        [[nodiscard]] static Result<ComponentTypeId> Parse(std::string_view value);

        /** @brief Returns the persistent identifier text. */
        [[nodiscard]] const std::string &Value() const noexcept;
        /** @brief Reports whether this value contains a parsed identity. */
        [[nodiscard]] bool IsValid() const noexcept;
        [[nodiscard]] auto operator<=>(const ComponentTypeId &) const noexcept = default;

    private:
        explicit ComponentTypeId(std::string value) : value_(std::move(value)) {}

        std::string value_;
    };
}  // namespace Horo::Gameplay
