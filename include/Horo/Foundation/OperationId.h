#pragma once

/** @file OperationId.h @brief Process-local user-facing operation identity. */

#include <cstdint>

namespace Horo {
    /** @brief Identity assigned by the user-facing operation store. */
    using OperationId = std::uint64_t;
}  // namespace Horo
