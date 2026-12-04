#pragma once

/** @file BehaviorDescriptor.h @brief Reflected field and scheduling metadata for gameplay behavior registration. */

#include "Horo/Gameplay/BehaviorField.h"
#include "Horo/Gameplay/BehaviorTypeId.h"

#include <cstdint>
#include <string>
#include <vector>

namespace Horo::Gameplay {
    /** @brief Runtime phase in which a behavior callback participates. */
    enum class BehaviorPhase : std::uint8_t {
        PrePhysics,
        Physics,
        PostPhysics,
        Gameplay,
        Presentation,
        RenderExtraction,
    };

    /** @brief Declarative component-access contract used for schedule validation. */
    struct BehaviorComponentAccess {
        std::vector<std::string> reads;
        std::vector<std::string> writes;
        [[nodiscard]] bool operator==(const BehaviorComponentAccess &) const noexcept = default;
    };

    /** @brief Scheduling metadata for one behavior phase. */
    struct BehaviorPhaseDescriptor {
        BehaviorPhase phase{BehaviorPhase::Gameplay};
        std::string nodeId;
        BehaviorComponentAccess access;
        std::vector<std::string> after;
        std::vector<std::string> before;
    };

    /** @brief Generic editor metadata for one serialized behavior field. */
    struct BehaviorFieldDescriptor {
        std::string name;
        BehaviorFieldValue defaultValue;
    };

    /** @brief Complete language-neutral metadata for an attachable behavior type. */
    struct BehaviorDescriptor {
        BehaviorTypeId typeId;
        std::uint32_t schemaVersion{1};
        std::string displayName;
        std::string category;
        bool allowMultiple{false};
        std::vector<BehaviorFieldDescriptor> fields;
        std::vector<BehaviorPhaseDescriptor> phases;
    };
}  // namespace Horo::Gameplay
