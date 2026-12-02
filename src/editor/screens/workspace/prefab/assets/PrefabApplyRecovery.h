#pragma once

/** @file PrefabApplyRecovery.h @brief Recovery evidence for a paired Prefab and Scene publication. */

#include "Horo/Assets/AssetSourceTypes.h"
#include "Horo/Foundation/ErrorCode.h"
#include "editor/screens/workspace/prefab/PrefabApplyRecoveryState.h"

#include <filesystem>
#include <optional>

namespace Horo::Editor {
    /** @brief Remaining compensation evidence when the exact installed bytes could not be restored. */
    struct PrefabApplyRecovery final {
        std::filesystem::path path;
        Assets::AssetSourceCapture original;
        Assets::AssetSourceIdentity installed;
        std::optional<Assets::AssetSourceIdentity> restoredUnconfirmed;
        Error failure;
    };

    /** @brief The exact planned, original, and last reviewed byte identities of one destination. */
    struct PrefabApplyRecoveryFile final {
        std::filesystem::path path;
        Assets::AssetSourceIdentity original;
        Assets::AssetSourceIdentity planned;
        Assets::AssetSourceIdentity observed;

        bool operator==(const PrefabApplyRecoveryFile &) const = default;
    };

    /** @brief Immutable recovery evidence for a review of the two guarded canonical files. */
    struct PrefabApplyRecoveryCandidate final {
        Assets::AssetSourceIdentity capsule;
        PrefabApplyRecoveryFile prefab;
        PrefabApplyRecoveryFile scene;
        PrefabApplyRecoveryAction action;

        bool operator==(const PrefabApplyRecoveryCandidate &) const = default;
    };
}  // namespace Horo::Editor
