/** @file QuestManipulation.h
 * @brief Frame-rate independent thumbstick motion and camera ownership.
 */
#pragma once
#include <algorithm>
#include <cmath>

namespace HoroQuest {
    struct Translation {
        float side{}, depth{};

        static float response(float value) {
            const float amount = std::clamp((std::abs(value) - .16f) / .84f, 0.f, 1.f);
            return std::copysign(amount * amount, value);
        }

        /** @brief Integrate meters per frame. Full squeeze gives one fifth speed. */
        static Translation step(float x, float y, float squeeze, float dt) {
            const float seconds = std::clamp(dt, 0.f, .04f) * (1.f - .8f * std::clamp(squeeze, 0.f, 1.f));
            return {response(x) * 1.5f * seconds, response(y) * 2.4f * seconds};
        }
    };

    /** @brief Suppress walking until the editing stick returns to neutral. */
    struct EditStick {
        bool captured{};

        struct Step {
            float yaw{}, pitch{}, scale{1};
        };

        Step update(float x, float y, bool rotate, bool scale, float seconds, float longest) {
            captured = rotate || scale || (captured && std::hypot(x, y) > .16f);
            const float dx = Translation::response(x) * seconds;
            const float dy = Translation::response(y) * seconds;
            const float factor = scale && longest > 0
                                     ? std::clamp(std::exp(dy * 1.35f), std::min(1.f, .04f / longest), std::max(1.f, 9.95f / longest))
                                     : 1.f;
            return {rotate ? -dx * 2.f : 0.f, rotate && !scale ? dy * 2.f : 0.f, factor};
        }
    };

    /** @brief Ease the grab point toward the hand until the user steers again. */
    struct Recall {
        bool active{};

        float advance(bool click, float distance, float dt, Translation delta) {
            if (click)
                active = true;
            else if (delta.depth != 0 || delta.side != 0)
                active = false;
            constexpr float target = .38f;
            if (distance <= target + .005f)
                active = false;
            return active ? (distance - target) * (std::exp(-6.f * dt) - 1.f) : 0.f;
        }
    };

    /** @brief A turn requires a new horizontal deflection after any captured gesture. */
    struct TurnGate {
        bool blocked{};

        int direction(float x, float y, bool captured) {
            if (captured) {
                blocked = true;
                return 0;
            }
            if (std::hypot(x, y) < .28f)
                blocked = false;
            if (blocked || std::abs(x) <= .7f)
                return 0;
            blocked = true;
            return x > 0 ? 1 : -1;
        }
    };
}  // namespace HoroQuest
