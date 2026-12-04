#pragma once

/** @file GameplayInputAction.h @brief Semantic gameplay action identity and tick-assigned input value. */

#include <compare>
#include <string>
#include <utility>

namespace Horo::Gameplay {
    /** @brief Stable semantic gameplay action identity. */
    class GameplayActionId final {
    public:
        GameplayActionId() = default;

        explicit GameplayActionId(std::string value) : value_(std::move(value)) {}

        [[nodiscard]] bool IsValid() const noexcept {
            return !value_.empty();
        }

        [[nodiscard]] const std::string &Value() const noexcept {
            return value_;
        }

        [[nodiscard]] auto operator<=>(const GameplayActionId &) const noexcept = default;

    private:
        std::string value_;
    };

    /** @brief Immutable tick-assigned semantic input value. */
    struct GameplayInputAction {
        GameplayActionId action;
        float x{};
        float y{};
        bool down{};
        bool pressed{};
        bool released{};
    };
}  // namespace Horo::Gameplay
