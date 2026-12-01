#pragma once

/**
 * @file ComponentInspectionStatus.h
 * @brief Compatibility status of persistent project-owned gameplay data.
 */

#include <cstdint>

namespace Horo::Gameplay {
    /** @brief Compatibility state of one persistent payload against the active registry. */
    enum class ComponentInspectionStatus : std::uint8_t {
        Current,
        MigrationRequired,
        MissingDescriptor,
        UnsupportedOlderSchema,
        NewerSchema,
        InvalidEnvelope,
    };
}  // namespace Horo::Gameplay
