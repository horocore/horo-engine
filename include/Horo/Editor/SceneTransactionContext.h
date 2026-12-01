#pragma once

/** @file SceneTransactionContext.h @brief Exact identity and authorization fence for an authored Scene edit. */

#include "Horo/Assets/AssetId.h"
#include "Horo/Foundation/CancellationToken.h"

#include <cstdint>

namespace Horo::Editor {
    /** @brief Host-issued document opening identity, independent of addresses and generated objects. */
    struct SceneTransactionSession final {
        Assets::AssetId owner;
        std::uint64_t generation{};
        [[nodiscard]] bool operator==(const SceneTransactionSession &) const noexcept = default;
    };

    /** @brief Explicit owner-phase permission and revision fence with default-denied admission. */
    struct SceneTransactionContext final {
        SceneTransactionSession session;
        std::uint64_t revision{};
        std::uint64_t state{};
        bool canEdit{};
        CancellationToken cancellation;
    };
}  // namespace Horo::Editor
