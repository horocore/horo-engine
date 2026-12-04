#pragma once

/** @file ConfigurationRevision.h @brief Immutable configuration publication identity. */

#include <cstdint>

namespace Horo {
    /** @brief Revision of a resolved configuration snapshot. */
    using ConfigurationRevision = std::uint64_t;
}  // namespace Horo
