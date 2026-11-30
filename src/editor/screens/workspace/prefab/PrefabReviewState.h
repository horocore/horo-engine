#pragma once

/** @file PrefabReviewState.h @brief Display state and typed outcomes for Prefab review. */
#include "Horo/Foundation/Result.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Editor {
    /** @brief The explicit resolution allowed by the reviewed durable boundary. */
    enum class PrefabApplyRecoveryAction : std::uint8_t { RestoreOriginals, KeepPublished };

    /** @brief Workspace presentation of the paired authoring recovery route. */
    enum class PrefabApplyRecoveryNotice : std::uint8_t { None, Reopen, Invalid, Blocked, Failed };

    /** @brief Stable source-local difference between a retained draft and one disk revision. */
    enum class PrefabExternalChange : std::uint8_t { DraftOnly, DiskOnly, Modified };

    /** @brief Display values for one changed member. */
    struct PrefabExternalMemberDifference final {
        std::uint32_t localObjectSlot{};
        PrefabExternalChange change;
        std::string draftName;
        std::string diskName;
        bool parentChanged{};
        bool transformChanged{};
        bool payloadChanged{};
    };

    /** @brief Immutable comparison details presented to the user. */
    struct PrefabExternalDifferences final {
        std::vector<PrefabExternalMemberDifference> members;
        std::optional<Error> diskError;
        bool compositionChanged{};
    };
}  // namespace Horo::Editor
