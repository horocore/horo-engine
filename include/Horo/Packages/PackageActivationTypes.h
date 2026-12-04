#pragma once

/** @file PackageActivationTypes.h @brief Package activation selections, host boundaries and reported outcomes. */

#include "Horo/Extensions/ExtensionModuleRole.h"
#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Packages/PackageDependencyResolver.h"
#include "Horo/Packages/PackagePath.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Horo::Packages {
    /** @brief Explicit portable enablement selection; it carries no execution trust or host path. */
    struct EnabledPackageExtension final {
        HoroPackageId package;
        PackagePath descriptor;
    };

    /** @brief Runtime boundaries where composition is permitted; normal runtime mutation is rejected. */
    enum class PackageActivationBoundary : std::uint8_t {
        Startup,
        Quiescent,
        Running
    };

    /** @brief Required work rolls back its candidate composition; optional failure is an attributed role outcome. */
    enum class PackageModuleRequirement : std::uint8_t {
        Required,
        Optional
    };

    /** @brief Explicit enablement selection; trust and compatibility are independently checked against installed bytes. */
    struct EnabledPackageModule final {
        HoroPackageId package;
        PackagePath descriptor;
        std::string module;
        Extensions::ExtensionModuleRole role{Extensions::ExtensionModuleRole::BackendCapability};
        PackageModuleRequirement requirement{PackageModuleRequirement::Required};
    };

    /** @brief One role's immutable lifecycle disposition, separate from package installation. */
    enum class PackageModuleOutcome : std::uint8_t {
        Installed,
        Enabled,
        Trusted,
        Compatible,
        Loaded,
        Active,
        Unavailable,
        Denied,
        Incompatible,
        Failed,
        Retiring,
        Retired
    };

    /** @brief Bounded attributed evidence; the original error remains actionable across the host boundary. */
    struct PackageModuleReport final {
        HoroPackageId package;
        std::string module;
        Extensions::ExtensionModuleRole role;
        std::string host;
        std::uint64_t generation{};
        PackageModuleOutcome outcome{PackageModuleOutcome::Installed};
        std::optional<Error> diagnostic;
        std::vector<PackageModuleOutcome> phases; /**< Actual completed admission/host milestones in order. */
    };
}  // namespace Horo::Packages
