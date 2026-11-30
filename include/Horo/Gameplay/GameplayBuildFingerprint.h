#pragma once

/** @file GameplayBuildFingerprint.h @brief Exact native gameplay SDK identity for build tooling and module hosts. */

#include <string_view>

namespace Horo::Gameplay {
    /** @brief Returns the build fingerprint required by the current host.
     * @return The exact SDK, compiler, and platform identity with static lifetime. */
    [[nodiscard]] std::string_view CurrentGameplayBuildFingerprint() noexcept;
}  // namespace Horo::Gameplay
