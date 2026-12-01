#pragma once

/** @file BehaviorField.h @brief Shared serialized gameplay behavior field values and bounds. */

#include "Horo/Math/SceneMath.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>

namespace Horo::Gameplay {
    /** @brief Maximum number of fields in a persisted behavior or its schema. */
    inline constexpr std::size_t MaximumBehaviorFields = 128;
    /** @brief Maximum byte length of a serialized behavior field name. */
    inline constexpr std::size_t MaximumBehaviorFieldNameBytes = 96;

    /** @brief Supported schema-checked value types for generic behavior authoring fields. */
    using BehaviorFieldValue =
        std::variant<std::monostate, bool, std::int64_t, double, std::string, Math::Vec2, Math::Vec3, Math::Quaternion>;

    /** @brief One stable serialized authoring property. */
    struct BehaviorField {
        std::string name;
        BehaviorFieldValue value;
        [[nodiscard]] bool operator==(const BehaviorField &) const noexcept = default;
    };
}  // namespace Horo::Gameplay
