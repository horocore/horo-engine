#pragma once

/** @file SceneVector.h @brief Backend-neutral scene vectors and constexpr arithmetic. */

#include <compare>

namespace Horo::Math {
    /** @brief Two-dimensional float vector. */
    struct Vec2 {
        float x{0.0F};
        float y{0.0F};

        [[nodiscard]] constexpr Vec2 operator+() const noexcept {
            return *this;
        }

        [[nodiscard]] constexpr Vec2 operator-() const noexcept {
            return {-x, -y};
        }

        [[nodiscard]] friend constexpr Vec2 operator+(Vec2 lhs, Vec2 rhs) noexcept {
            return {lhs.x + rhs.x, lhs.y + rhs.y};
        }

        [[nodiscard]] friend constexpr Vec2 operator-(Vec2 lhs, Vec2 rhs) noexcept {
            return {lhs.x - rhs.x, lhs.y - rhs.y};
        }

        [[nodiscard]] friend constexpr Vec2 operator*(Vec2 lhs, float scalar) noexcept {
            return {lhs.x * scalar, lhs.y * scalar};
        }

        [[nodiscard]] friend constexpr Vec2 operator*(float scalar, Vec2 value) noexcept {
            return {value.x * scalar, value.y * scalar};
        }

        [[nodiscard]] friend constexpr Vec2 operator/(Vec2 lhs, float scalar) noexcept {
            return {lhs.x / scalar, lhs.y / scalar};
        }

        constexpr Vec2 &operator+=(Vec2 rhs) noexcept {
            x += rhs.x;
            y += rhs.y;
            return *this;
        }

        constexpr Vec2 &operator-=(Vec2 rhs) noexcept {
            x -= rhs.x;
            y -= rhs.y;
            return *this;
        }

        constexpr Vec2 &operator*=(float scalar) noexcept {
            x *= scalar;
            y *= scalar;
            return *this;
        }

        constexpr Vec2 &operator/=(float scalar) noexcept {
            x /= scalar;
            y /= scalar;
            return *this;
        }

        [[nodiscard]] constexpr auto operator<=>(const Vec2 &) const noexcept = default;
    };

    /** @brief Three-dimensional float vector in Horo's right-handed, Y-up scene space. */
    struct Vec3 {
        float x{0.0F};
        float y{0.0F};
        float z{0.0F};

        [[nodiscard]] constexpr Vec3 operator+() const noexcept {
            return *this;
        }

        [[nodiscard]] constexpr Vec3 operator-() const noexcept {
            return {-x, -y, -z};
        }

        [[nodiscard]] friend constexpr Vec3 operator+(Vec3 lhs, Vec3 rhs) noexcept {
            return {lhs.x + rhs.x, lhs.y + rhs.y, lhs.z + rhs.z};
        }

        [[nodiscard]] friend constexpr Vec3 operator-(Vec3 lhs, Vec3 rhs) noexcept {
            return {lhs.x - rhs.x, lhs.y - rhs.y, lhs.z - rhs.z};
        }

        [[nodiscard]] friend constexpr Vec3 operator*(Vec3 lhs, float scalar) noexcept {
            return {lhs.x * scalar, lhs.y * scalar, lhs.z * scalar};
        }

        [[nodiscard]] friend constexpr Vec3 operator*(float scalar, Vec3 value) noexcept {
            return {value.x * scalar, value.y * scalar, value.z * scalar};
        }

        [[nodiscard]] friend constexpr Vec3 operator/(Vec3 lhs, float scalar) noexcept {
            return {lhs.x / scalar, lhs.y / scalar, lhs.z / scalar};
        }

        constexpr Vec3 &operator+=(Vec3 rhs) noexcept {
            x += rhs.x;
            y += rhs.y;
            z += rhs.z;
            return *this;
        }

        constexpr Vec3 &operator-=(Vec3 rhs) noexcept {
            x -= rhs.x;
            y -= rhs.y;
            z -= rhs.z;
            return *this;
        }

        constexpr Vec3 &operator*=(float scalar) noexcept {
            x *= scalar;
            y *= scalar;
            z *= scalar;
            return *this;
        }

        constexpr Vec3 &operator/=(float scalar) noexcept {
            x /= scalar;
            y /= scalar;
            z /= scalar;
            return *this;
        }

        [[nodiscard]] constexpr auto operator<=>(const Vec3 &) const noexcept = default;
    };

    /** @brief Four-dimensional float vector used for homogeneous coordinates. */
    struct Vec4 {
        float x{0.0F};
        float y{0.0F};
        float z{0.0F};
        float w{0.0F};

        [[nodiscard]] constexpr Vec4 operator+() const noexcept {
            return *this;
        }

        [[nodiscard]] constexpr Vec4 operator-() const noexcept {
            return {-x, -y, -z, -w};
        }

        [[nodiscard]] friend constexpr Vec4 operator+(Vec4 lhs, Vec4 rhs) noexcept {
            return {lhs.x + rhs.x, lhs.y + rhs.y, lhs.z + rhs.z, lhs.w + rhs.w};
        }

        [[nodiscard]] friend constexpr Vec4 operator-(Vec4 lhs, Vec4 rhs) noexcept {
            return {lhs.x - rhs.x, lhs.y - rhs.y, lhs.z - rhs.z, lhs.w - rhs.w};
        }

        [[nodiscard]] friend constexpr Vec4 operator*(Vec4 lhs, float scalar) noexcept {
            return {lhs.x * scalar, lhs.y * scalar, lhs.z * scalar, lhs.w * scalar};
        }

        [[nodiscard]] friend constexpr Vec4 operator*(float scalar, Vec4 value) noexcept {
            return {value.x * scalar, value.y * scalar, value.z * scalar, value.w * scalar};
        }

        [[nodiscard]] friend constexpr Vec4 operator/(Vec4 lhs, float scalar) noexcept {
            return {lhs.x / scalar, lhs.y / scalar, lhs.z / scalar, lhs.w / scalar};
        }

        constexpr Vec4 &operator+=(Vec4 rhs) noexcept {
            x += rhs.x;
            y += rhs.y;
            z += rhs.z;
            w += rhs.w;
            return *this;
        }

        constexpr Vec4 &operator-=(Vec4 rhs) noexcept {
            x -= rhs.x;
            y -= rhs.y;
            z -= rhs.z;
            w -= rhs.w;
            return *this;
        }

        constexpr Vec4 &operator*=(float scalar) noexcept {
            x *= scalar;
            y *= scalar;
            z *= scalar;
            w *= scalar;
            return *this;
        }

        constexpr Vec4 &operator/=(float scalar) noexcept {
            x /= scalar;
            y /= scalar;
            z /= scalar;
            w /= scalar;
            return *this;
        }

        [[nodiscard]] constexpr auto operator<=>(const Vec4 &) const noexcept = default;
    };

    [[nodiscard]] constexpr float Dot(Vec2 lhs, Vec2 rhs) noexcept {
        return lhs.x * rhs.x + lhs.y * rhs.y;
    }

    [[nodiscard]] constexpr float Dot(Vec3 lhs, Vec3 rhs) noexcept {
        return lhs.x * rhs.x + lhs.y * rhs.y + lhs.z * rhs.z;
    }

    [[nodiscard]] constexpr float Dot(Vec4 lhs, Vec4 rhs) noexcept {
        return lhs.x * rhs.x + lhs.y * rhs.y + lhs.z * rhs.z + lhs.w * rhs.w;
    }

    [[nodiscard]] constexpr Vec3 Cross(Vec3 lhs, Vec3 rhs) noexcept {
        return {lhs.y * rhs.z - lhs.z * rhs.y, lhs.z * rhs.x - lhs.x * rhs.z, lhs.x * rhs.y - lhs.y * rhs.x};
    }

    [[nodiscard]] constexpr float LengthSquared(Vec2 value) noexcept {
        return Dot(value, value);
    }

    [[nodiscard]] constexpr float LengthSquared(Vec3 value) noexcept {
        return Dot(value, value);
    }

    [[nodiscard]] constexpr float LengthSquared(Vec4 value) noexcept {
        return Dot(value, value);
    }

    [[nodiscard]] constexpr Vec2 Lerp(Vec2 from, Vec2 to, float alpha) noexcept {
        return from + (to - from) * alpha;
    }

    [[nodiscard]] constexpr Vec3 Lerp(Vec3 from, Vec3 to, float alpha) noexcept {
        return from + (to - from) * alpha;
    }

    [[nodiscard]] constexpr Vec4 Lerp(Vec4 from, Vec4 to, float alpha) noexcept {
        return from + (to - from) * alpha;
    }
}  // namespace Horo::Math
