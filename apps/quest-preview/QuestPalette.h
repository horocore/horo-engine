/** @file QuestPalette.h
 * @brief Right-hand radial palette with clockwise slots starting at twelve o'clock.
 */
#pragma once
#include <cmath>

namespace HoroQuest {
    struct Palette {
        static constexpr float diameter = .30f, orbit = .35f, radius = .115f;

        struct Point {
            float x, y;
        };

        static Point center(int slot) {
            const float angle = (slot - 1) * .7853981634f;
            return {orbit * std::sin(angle), -orbit * std::cos(angle)};
        }

        static constexpr int addMesh = 9;
        bool open{};
        bool waitNeutral{};
        int selected{};

        /** @brief Keep the previous selection at rest and near sector boundaries. */
        void aim(float x, float y) {
            const float length = std::hypot(x, y);
            if (length < .45f)
                return;
            if (selected) {
                const auto p = center(selected);
                if (p.x * x - p.y * y > orbit * length * .891f)
                    return;
            }
            selected = 1 + (int(std::round(std::atan2(x, y) / .7853981634f)) + 8) % 8;
        }

        /** @brief Handle button press edges. Return a slot only on confirmation. */
        int update(float x, float y, bool accept, bool cancel) {
            if (!open) {
                if (accept && !cancel) {
                    open = true;
                    selected = 0;
                }
                return 0;
            }
            aim(x, y);
            if (!accept && !cancel)
                return 0;
            open = false;
            waitNeutral = true;
            return cancel ? 0 : (selected ? selected : addMesh);
        }

        /** @brief Prevent a held direction from turning the camera after closing. */
        bool consumesStick(float x, float y) {
            if (std::hypot(x, y) < .28f)
                waitNeutral = false;
            return open || waitNeutral;
        }
    };
}  // namespace HoroQuest
