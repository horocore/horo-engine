#pragma once

/** @file PhysicsInspectorChoices.h @brief Named project references published to Physics Inspector presentation. */

#include "Horo/Assets/AssetId.h"
#include "Horo/Physics/PhysicsFilterIdentity.h"

#include <string>

namespace Horo::Editor {
    /** @brief Name and stable identity of a project collision profile available to the Inspector. */
    struct PhysicsProfileChoice {
        Physics::CollisionProfileId id;
        std::string name;
    };

    /** @brief Name and stable identity of a registered Physics material. */
    struct PhysicsMaterialChoice {
        Assets::AssetId id;
        std::string name;
    };
}  // namespace Horo::Editor
