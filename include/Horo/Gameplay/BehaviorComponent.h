#pragma once

/** @file BehaviorComponent.h @brief Persisted gameplay behavior attachment and validation contract. */

#include "Horo/Foundation/Result.h"
#include "Horo/Gameplay/BehaviorField.h"
#include "Horo/Gameplay/BehaviorInstanceId.h"
#include "Horo/Gameplay/BehaviorTypeId.h"

#include <cstdint>
#include <vector>

namespace Horo::Gameplay {
    /** @brief Persistent scene payload for one object-attached behavior instance. */
    struct BehaviorComponent {
        BehaviorInstanceId instanceId;
        BehaviorTypeId typeId;
        std::uint32_t schemaVersion{1};
        bool enabled{true};
        std::vector<BehaviorField> fields;
        [[nodiscard]] bool operator==(const BehaviorComponent &) const noexcept = default;
    };

    /**
     * @brief Validates one persistent behavior payload without requiring its implementation descriptor.
     * @param component Candidate payload.
     * @return Success or a typed bounded-data error.
     */
    [[nodiscard]] Result<void> ValidateBehaviorComponent(const BehaviorComponent &component);
}  // namespace Horo::Gameplay
