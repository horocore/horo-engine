#pragma once

/** @file GameplayTypeIdentityErrors.h @brief Diagnostics for malformed persistent gameplay type identities. */

#include "Horo/Foundation/ErrorCode.h"

namespace Horo::Gameplay::GameplayErrors {
    /** @brief The persistent behavior type ID did not satisfy the project namespace contract. */
    extern const ErrorCodeDescriptor InvalidBehaviorTypeId;
    /** @brief The persistent component type ID did not satisfy the project namespace contract. */
    extern const ErrorCodeDescriptor InvalidComponentTypeId;
}  // namespace Horo::Gameplay::GameplayErrors
