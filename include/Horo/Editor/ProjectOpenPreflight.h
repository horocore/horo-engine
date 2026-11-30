#pragma once

/** @file ProjectOpenPreflight.h @brief Read-only project compatibility and recovery inspection. */

#include "Horo/Editor/ProjectMigrationTransaction.h"

#include <filesystem>
#include <optional>

namespace Horo::Editor {
    /** @brief Read-only compatibility, recovery, and migration-plan projection shared by startup surfaces. */
    struct ProjectOpenPreflightSnapshot {
        Application::ProjectCompatibilitySnapshot compatibility;
        MigrationRecoverySnapshot recovery;
        std::optional<Application::ProjectMigrationPlan> migrationPlan;
    };

    /** @brief Performs bounded project-open classification without acquiring mutation authority. */
    class ProjectOpenPreflightService {
    public:
        /**
         * @brief Creates a read-only preflight authority from the transaction recovery inspector.
         * @param transactions Transaction service used only for non-mutating recovery classification.
         */
        explicit ProjectOpenPreflightService(ProjectMigrationTransactionService &transactions);
        /**
         * @brief Inspects recovery evidence, compatibility, and an available migration chain without mutation.
         * @param projectRoot Canonical project root to inspect.
         * @return Mutually exclusive compatibility result, recovery evidence, and optional migration plan.
         */
        [[nodiscard]] ProjectOpenPreflightSnapshot Inspect(const std::filesystem::path &projectRoot) const;

    private:
        ProjectMigrationTransactionService &transactions_;
        std::optional<Application::ProjectMigrationRegistry> registry_;
        std::optional<Application::ProjectMigrationSupportDescriptor> support_;
        std::optional<Error> catalogError_;
    };
}  // namespace Horo::Editor
