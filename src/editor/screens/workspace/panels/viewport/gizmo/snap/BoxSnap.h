/** @file BoxSnap.h
 * @brief Allocation-free oriented bounds snapping shared by the viewport and standalone Quest preview.
 */
#pragma once
#include <array>
#include <cmath>

namespace Horo::Snap {
    struct Point {
        float x, y, z;

        Point operator+(Point b) const {
            return {x + b.x, y + b.y, z + b.z};
        }

        Point operator-(Point b) const {
            return {x - b.x, y - b.y, z - b.z};
        }

        Point operator*(float s) const {
            return {x * s, y * s, z * s};
        }

        float dot(Point b) const {
            return x * b.x + y * b.y + z * b.z;
        }

        float length() const {
            return std::sqrt(dot(*this));
        }

        Point cross(Point b) const {
            return {y * b.z - z * b.y, z * b.x - x * b.z, x * b.y - y * b.x};
        }
    };

    template <class V> Point point(V v) {
        return {v.x, v.y, v.z};
    }

    /** @brief Center and three transformed half axes, including nonuniform scale. */
    struct Box {
        Point center;
        std::array<Point, 3> axes;

        float radius() const {
            return axes[0].length() + axes[1].length() + axes[2].length();
        }

        float support(Point n) const {
            return std::abs(n.dot(axes[0])) + std::abs(n.dot(axes[1])) + std::abs(n.dot(axes[2]));
        }

        Point anchor(int i) const {
            return center + axes[0] * float(i % 3 - 1) + axes[1] * float(i / 3 % 3 - 1) + axes[2] * float(i / 9 - 1);
        }
    };

    /** @brief Require a separating face after alignment so matching corners cannot nest the boxes. */
    inline bool separated(const Box &a, const Box &b, Point between) {
        for (int i = 0; i < 3; ++i) {
            const auto n = a.axes[i].cross(a.axes[(i + 1) % 3]);
            const float length = n.length();
            if (length > 1e-8f && std::abs(n.dot(between)) + 1e-5f * length >= a.support(n) + b.support(n))
                return true;
        }
        return false;
    }

    struct Match {
        Point source{}, target{};
        float squared = .32f * .32f;
        bool visible = false;

        bool engaged() const {
            return visible && squared <= .14f * .14f;
        }

        Point correction() const {
            return target - source;
        }

        /** @brief Search face centers first to prefer them over equivalent edge and corner pairs. */
        void consider(const Box &a, const Box &b) {
            constexpr int order[] = {4, 10, 12, 14, 16, 22, 1, 3, 5, 7, 9, 11, 15, 17, 19, 21, 23, 25, 0, 2, 6, 8, 18, 20, 24, 26};
            if ((b.center - a.center).length() > a.radius() + b.radius() + .32f)
                return;
            for (int i : order) {
                const auto p = a.anchor(i);
                for (int j : order) {
                    const auto q = b.anchor(j);
                    const auto delta = q - p;
                    const float d = delta.dot(delta);
                    if (!(d < squared))
                        continue;
                    const auto between = b.center - a.center - delta;
                    if (separated(a, b, between) || separated(b, a, between)) {
                        *this = {p, q, d, true};
                    }
                }
            }
        }
    };
}  // namespace Horo::Snap
