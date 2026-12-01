#pragma once

/** @file SceneCellSchemas.h
 * @brief Inert project schema descriptors used by Scene cell cooking.
 */
#include "Horo/Gameplay/BehaviorTypeId.h"
#include "Horo/Gameplay/ComponentTypeId.h"

#include <cstdint>

namespace Horo::Runtime {
    /** @brief Exact supported gameplay component schema from the captured project cook configuration. */
    struct SceneCellComponentSchema final {
        Gameplay::ComponentTypeId type;
        std::uint32_t version{};
    };

    /** @brief Exact supported behavior schema for the captured project cook configuration. */
    struct SceneCellBehaviorSchema final {
        Gameplay::BehaviorTypeId type;
        std::uint32_t version{};
    };
}  // namespace Horo::Runtime
