#pragma once

/** @file EnvironmentQueryChannelChoice.h @brief Project query-channel choice presented in EQS authoring. */

#include "Horo/Physics/PhysicsFilterIdentity.h"

#include <string>

namespace Horo::Editor {
    /** @brief Stable channel identity and its project display label. */
    struct PhysicsQueryChannelChoice final {
        Physics::PhysicsQueryChannelId id;
        std::string name;
    };
}  // namespace Horo::Editor
