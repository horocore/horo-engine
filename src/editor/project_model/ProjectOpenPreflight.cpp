#include "Horo/Editor/ProjectOpenPreflight.h"

#include "Horo/Application/ProjectMigrationCatalog.h"
#include "src/application/project/ProjectErrors.h"

#include <utility>

namespace Horo::Editor {
    using namespace Application;

    /** @copydoc ProjectOpenPreflightService::ProjectOpenPreflightService */
    ProjectOpenPreflightService::ProjectOpenPreflightService(ProjectMigrationTransactionService &transactions)
        : transactions_(transactions) {
        if (auto catalog = BuildBuiltInProjectMigrationCatalog(); catalog.HasError())
            catalogError_ = catalog.ErrorValue();
        else {
            if (auto registry = ProjectMigrationRegistry::Create(catalog.Value()); registry.HasError())
                catalogError_ = registry.ErrorValue();
            else
                registry_.emplace(std::move(registry).Value());
        }
        if (auto support = BuildBuiltInProjectMigrationSupportDescriptor(); support.HasError())
            catalogError_ = support.ErrorValue();
        else
            support_.emplace(std::move(support).Value());
    }

    /** @copydoc ProjectOpenPreflightService::Inspect */
    ProjectOpenPreflightSnapshot ProjectOpenPreflightService::Inspect(const std::filesystem::path &projectRoot) const {
        using enum ProjectCompatibilityStatus;
        ProjectOpenPreflightSnapshot snapshot{.compatibility = InspectProjectCompatibility(projectRoot),
                                              .recovery = transactions_.InspectPendingRecovery(projectRoot)};
        if (snapshot.recovery.action != MigrationRecoveryAction::None) {
            snapshot.compatibility.status = RecoveryRequired;
            // A valid pending journal can describe a recovery action without carrying a failure of its own.
            snapshot.compatibility.diagnostic = snapshot.recovery.diagnostic.value_or(
                MakeError(ProjectErrors::MigrationRecoveryFailed, "Pending migration recovery blocks project preflight."));
            return snapshot;
        }
        if ((snapshot.compatibility.status == MigrationPathMissing || snapshot.compatibility.status == AutomaticMigrationRequired) &&
            snapshot.compatibility.metadata.has_value() && snapshot.compatibility.sourceBaseline.has_value()) {
            if (!registry_.has_value() || !support_.has_value()) {
                snapshot.compatibility.status = MigrationPathMissing;
                snapshot.compatibility.diagnostic = catalogError_;
                return snapshot;
            }
            auto plan =
                registry_->Plan(*snapshot.compatibility.sourceBaseline, snapshot.compatibility.metadata->persistentContract, *support_);
            if (plan.HasValue()) {
                snapshot.compatibility.status = AutomaticMigrationRequired;
                snapshot.migrationPlan.emplace(std::move(plan).Value());
            } else {
                snapshot.compatibility.status = plan.ErrorValue().code.Value() == "project.migration.provider_missing"
                                                    ? RequiredProviderUnavailable
                                                    : MigrationPathMissing;
                snapshot.compatibility.diagnostic = plan.ErrorValue();
            }
        }
        return snapshot;
    }
}  // namespace Horo::Editor
