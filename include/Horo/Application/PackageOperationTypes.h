#pragma once

/** @file PackageOperationTypes.h @brief Application package commands, observed operations and plan evidence. */

#include "Horo/Packages/PackageActivationTypes.h"
#include "Horo/Packages/PackageLockfile.h"
#include "Horo/Packages/PackagePublisherEvidence.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace Horo::Application {
    /** @brief Adapter-independent operation kind; installation never implies execution approval. */
    enum class PackageOperationKind : std::uint8_t {
        Restore,
        Install,
        Activate,
        Disable,
        Remove
    };
    /** @brief Authoritative operation disposition, separate from installed and active package state. */
    enum class PackageOperationOutcome : std::uint8_t {
        Running,
        Succeeded,
        Failed,
        Cancelled
    };
    /** @brief Safe stable phase for structured UI/CLI/MCP progress. */
    enum class PackageOperationPhase : std::uint8_t {
        Admitted,
        Restoring,
        Installing,
        Activating,
        Completed,
        Removing
    };

    /** @brief Non-wrapping identity scoped to the explicitly injected application service. */
    struct PackageOperationId final {
        std::uint64_t value{};
        [[nodiscard]] auto operator<=>(const PackageOperationId &) const = default;
    };

    /** @brief Immutable bounded projection; diagnostics retain their typed original cause. */
    struct PackageOperationSnapshot final {
        PackageOperationId id;
        std::uint64_t revision{};
        PackageOperationKind kind{};
        PackageOperationPhase phase{PackageOperationPhase::Admitted};
        PackageOperationOutcome outcome{PackageOperationOutcome::Running};
        float completion{};
        std::size_t completedPackages{}, totalPackages{};
        std::optional<Error> diagnostic;
        std::optional<std::uint64_t> installedRevision; /**< Actual sealed availability publication, including before activation failure. */
        std::optional<std::uint64_t> activeGeneration;  /**< Actual existing active graph, never inferred from requested enablement. */
        std::optional<std::uint64_t> attemptedActivationGeneration; /**< Set only when this operation reached a lifecycle attempt. */
        std::vector<Packages::PackageModuleReport> moduleReports;   /**< Exact attempted role outcomes, including unpublished failures. */
    };

    /** @brief Evidence shown by adapters; neither value grants execution trust. */
    enum class PackagePlanVerification : std::uint8_t {
        LockedOnly,
        ArchiveVerified
    };

    /** @brief Immutable presentation record built from existing authoritative locked/verified evidence. */
    struct PackagePlanEntry final {
        Packages::LockedPackage locked;
        PackagePlanVerification verification{PackagePlanVerification::LockedOnly};
        std::optional<std::uint64_t> archiveBytes;
        std::optional<std::uint64_t> expandedBytes;
        std::optional<std::size_t> verifiedFiles;
        std::optional<Packages::PackagePublisherVerificationDecision> publisher;
        std::vector<Packages::LockedPackageReference> requiredBy; /**< Direct dependents in this exact plan, in package-ID order. */
    };

    /** @brief Complete bounded plan; semantic package-kind/license/import-copy facts remain explicitly unavailable.
     * @details Records carry only existing locked and verified archive evidence. Adapters must display missing
     * semantic facts as unavailable, never infer them from filenames, or use this presentation as execution approval.
     */
    struct PackagePlanSnapshot final {
        std::uint64_t revision{};
        std::vector<PackagePlanEntry> packages;
    };

    /** @brief Exact graph effects and live native ownership observed in one removal preview. */
    struct PackageRemovalPreview final {
        Packages::PackageRemovalGraphPreview graph;
        std::vector<Packages::HoroPackageId> activeOrRetiring; /**< Departing packages whose native owners have not drained. */
        bool supportsApply{};                                  /**< The host supplies saved-reference and publication authorities. */
    };
}  // namespace Horo::Application
