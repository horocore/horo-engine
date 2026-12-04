#pragma once

/** @file PrefabApplyRecoveryState.h @brief Typed resolution and display states for paired Prefab recovery. */

#include <cstdint>

namespace Horo::Editor {
    /** @brief The explicit resolution allowed by the reviewed durable boundary. */
    enum class PrefabApplyRecoveryAction : std::uint8_t {
        RestoreOriginals,
        KeepPublished
    };

    /** @brief Workspace presentation of the paired authoring recovery route. */
    enum class PrefabApplyRecoveryNotice : std::uint8_t {
        None,
        Reopen,
        Invalid,
        Blocked,
        Failed
    };
}  // namespace Horo::Editor
