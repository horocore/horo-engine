/** @file QuestMeshTray.h
 * @brief Transient mesh placement. Only a tracked release commits an object.
 */
#pragma once
#include <algorithm>
#include <cmath>

namespace HoroQuest {
    struct MeshTray {
        enum class Phase {
            Closed,
            Choosing,
            Placing
        };
        static constexpr int count = 3;
        static constexpr unsigned maxAdded = 128;
        Phase phase{};
        int hovered = -1;
        int mesh = -1;
        float distance{};
        bool armed{};

        void open() {
            *this = {};
            phase = Phase::Choosing;
        }

        void cancel() {
            *this = {};
        }

        /** @brief Score a controller tip or a forward ray against a spherical miniature. */
        static float hit(float along, float squaredDistance) {
            constexpr float radius = .063f;
            const float side = std::max(0.f, squaredDistance - along * along);
            if (squaredDistance < radius * radius)
                return 0.f;
            if (along < 0 || side > radius * radius)
                return -1.f;
            return along - std::sqrt(radius * radius - side);
        }

        /** @brief Advance placement and return true exactly once on release. */
        bool update(bool down, bool tracked, float depthStep, float reach) {
            if (!tracked) {
                cancel();
                return false;
            }
            if (phase == Phase::Choosing) {
                if (!down)
                    armed = true;
                else if (armed) {
                    armed = false;
                    if (hovered >= 0 && hovered < count) {
                        mesh = hovered;
                        distance = std::clamp(reach, .48f, 3.f);
                        phase = Phase::Placing;
                    }
                }
                return false;
            }
            if (phase != Phase::Placing)
                return false;
            if (!down) {
                phase = Phase::Closed;
                return true;
            }
            distance = std::clamp(distance + depthStep, .38f, 8.f);
            return false;
        }
    };
}  // namespace HoroQuest
