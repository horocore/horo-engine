#pragma once

/** @file ProjectCompatibilityStatus.h @brief Read-only project compatibility classification. */

#include <cstdint>

namespace Horo::Application {
    /** @brief Compatibility classification produced before a writable project session exists. */
    enum class ProjectCompatibilityStatus : std::uint8_t {
        Current,
        CompatibleReleaseLine,
        AutomaticMigrationRequired,
        RecoveryRequired,
        FutureVersion,
        MigrationPathMissing,
        RequiredProviderUnavailable,
        Corrupt,
        Inaccessible,
    };
}  // namespace Horo::Application
