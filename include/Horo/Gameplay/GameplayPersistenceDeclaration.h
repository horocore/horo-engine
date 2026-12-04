#pragma once

/** @file GameplayPersistenceDeclaration.h @brief Detached metadata for one installed gameplay persistence registration. */

#include "Horo/Gameplay/PersistenceRegistration.h"

namespace Horo::Gameplay {
    /** @brief Owned inert projection of one frozen durable registration; contains no source callback or module authority.
     * @details Values may outlive unload. Acquiring a source still requires the original admitted module's existing APIs.
     */
    struct GameplayPersistenceDeclaration final {
        Runtime::GameplayPersistenceDescriptor descriptor;
        PersistenceOwnerIdentity ownerIdentity;
    };
}  // namespace Horo::Gameplay
