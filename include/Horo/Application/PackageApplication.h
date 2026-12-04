#pragma once

/** @file PackageApplication.h
 * @brief One project-bound application operation owner shared by package presentation adapters.
 */
#include "Horo/Application/PackageOperationAccess.h"
#include "Horo/Packages/PackageLifecycle.h"
#include "Horo/Packages/PackageRequest.h"

#include <functional>
#include <thread>

namespace Horo::Application {
    /** @brief Host-prepared project publication work. It owns its removal reservation through completion. */
    using PackageRemovalWork = std::function<Result<void>(const CancellationToken &)>;

    /** @brief Exact host policy; no portable package request can approve execution or select a native loader. */
    struct PackageApplicationConfiguration final {
        Packages::PackageRestoreRequest restore;
        std::optional<Packages::ValidatedPackageLockfileV1> lockedPlan;   /**< Already validated host project snapshot, when available. */
        std::optional<Packages::ValidatedPackageRequest> portableRequest; /**< Exact request for the same locked snapshot. */
        std::function<Result<void>()> validateAdmission; /**< Owner-lane current metadata/policy check; retained through Close. */
        const WallClock *wallClock{};                    /**< Host clock retained through Close; mandatory for publisher verification. */
        std::size_t maximumEnabledDescriptors{64};       /**< Application bound for descriptor or module selections. */
        /** @brief Owner-lane callback that prepares a worker against the exact current project. Absent for read-only adapters. */
        std::function<Result<PackageRemovalWork>(const Packages::HoroPackageId &, std::shared_ptr<const Packages::PackageRemovalLease>)>
            prepareRemoval;
    };

    /**
     * @brief Serializes package mutations over existing restore, install and activation authorities.
     * @details All methods belong to the construction lane. The host exclusively routes mutations through this
     * service and retains jobs/authorities until Close succeeds. Restore and durable installation run on owned
     * background work; Pump never waits. Activation executes only at an explicit host quiescent boundary.
     * A failed/cancelled attempt preserves underlying authorities' committed state. Close requests cancellation
     * and returns busy while admitted work remains; abandoning a busy service violates its lifetime precondition.
     */
    class PackageApplication final : public IPackageOperationAccess {
        struct Impl;

    public:
        /** @brief Non-aggregate allocation authority issued only by the validating factory. */
        class ConstructionKey final {
            ConstructionKey() = default;
            friend class PackageApplication;
        };

        /** @brief Adopts factory-validated state through standard RAII allocation.
         * @param key Private factory authority. @param impl Complete validated state and its existing lifetime owners.
         * @details Clients continue to use Create; the allocation constructor cannot be called with a default key. */
        PackageApplication(const ConstructionKey &key, std::unique_ptr<Impl> impl) noexcept;

        /** @brief Binds existing authorities without restoring, installing, loading or discovering services.
         * @param jobs Existing job owner with explicit I/O capacity.
         * @param restore Existing verified graph restore authority.
         * @param install Existing durable availability authority.
         * @param lifecycle Existing execution/trust authority.
         * @param configuration Immutable host project/platform/request policy.
         * @return Inert owner or typed invalid composition failure.
         */
        [[nodiscard]] static Result<std::unique_ptr<PackageApplication>> Create(JobSystem &jobs, Packages::PackageRestoreService &restore,
                                                                                Packages::PackageInstallService &install,
                                                                                Packages::PackageLifecycleService &lifecycle,
                                                                                PackageApplicationConfiguration configuration);
        ~PackageApplication() noexcept override;
        PackageApplication(const PackageApplication &) = delete;
        PackageApplication &operator=(const PackageApplication &) = delete;
        /** @copydoc IPackageOperationAccess::Restore */
        [[nodiscard]] Result<PackageOperationId> Restore(const CancellationToken &cancellation = {}) override;
        /** @copydoc IPackageOperationAccess::Install */
        [[nodiscard]] Result<PackageOperationId> Install(const CancellationToken &cancellation = {}) override;
        /** @copydoc IPackageOperationAccess::Activate */
        [[nodiscard]] Result<PackageOperationId> Activate(std::span<const Packages::EnabledPackageExtension> enabled,
                                                          const CancellationToken &cancellation = {}) override;
        /** @copydoc IPackageOperationAccess::ActivateModules */
        [[nodiscard]] Result<PackageOperationId> ActivateModules(std::span<const Packages::EnabledPackageModule> enabled,
                                                                 const CancellationToken &cancellation = {}) override;
        /** @copydoc IPackageOperationAccess::Disable */
        [[nodiscard]] Result<PackageOperationId> Disable(const CancellationToken &cancellation = {}) override;
        /** @brief Advances completed work and, only when quiescent, queued activation without waiting.
         * @param boundary Actual host lifecycle boundary. @return Success or typed owner/closed failure. */
        [[nodiscard]] Result<void> Pump(Packages::PackageActivationBoundary boundary);
        /** @brief Returns the exact retained operation; stale IDs cannot observe a replacement attempt.
         * @param operation Expected operation identity. @return Immutable projection or typed stale/owner failure. */
        [[nodiscard]] Result<PackageOperationSnapshot> Query(PackageOperationId operation) const;
        /** @copydoc IPackageOperationAccess::Current */
        [[nodiscard]] Result<std::optional<PackageOperationSnapshot>> Current() const override;
        /** @brief Observes whether the current activation attempt has authoritative execution trust denial evidence.
         * @return True for the typed lifecycle trust-required cause in the terminal operation or an independently denied role,
         * false with no current denial, or typed owner-lane failure. Does not copy operation reports or change activation.
         */
        [[nodiscard]] Result<bool> ActivationTrustRequired() const;
        /** @copydoc IPackageOperationAccess::Plan */
        [[nodiscard]] Result<std::shared_ptr<const PackagePlanSnapshot>> Plan() const override;
        /** @copydoc IPackageOperationAccess::PreviewRemoval */
        [[nodiscard]] Result<Packages::PackageRemovalGraphPreview> PreviewRemoval(const Packages::HoroPackageId &package) const override;
        /** @copydoc IPackageOperationAccess::InspectRemoval */
        [[nodiscard]] Result<PackageRemovalPreview> InspectRemoval(const Packages::HoroPackageId &package) const override;
        /** @copydoc IPackageOperationAccess::Remove */
        [[nodiscard]] Result<PackageOperationId> Remove(const Packages::HoroPackageId &package,
                                                        const std::shared_ptr<const PackagePlanSnapshot> &reviewed,
                                                        const CancellationToken &cancellation = {}) override;
        /** @brief Observes durable withdrawal on the owner lane so the host can reload package metadata. @return Commit evidence. */
        [[nodiscard]] bool RemovalPublished() const noexcept;
        /**
         * @brief Previews an explicitly resolved candidate against the current project package plan.
         * @param candidate Portable intent for the candidate.
         * @param candidateLock Exact lock for that intent.
         * @return Read-only changes or typed stale authority, incompatibility, or request-to-lock failure.
         * @post Does not fetch artifacts, start an operation, or change the project.
         */
        [[nodiscard]] Result<Packages::PackageUpdatePreview> PreviewUpdate(const Packages::ValidatedPackageRequest &candidate,
                                                                           const Packages::ValidatedPackageLockfileV1 &candidateLock) const;
        /** @copydoc IPackageOperationAccess::RequestCancel */
        [[nodiscard]] Result<void> RequestCancel(PackageOperationId operation) override;
        /** @brief Stops admission and requests cancellation; never blocks or shuts borrowed authorities down.
         * @return Success once owned work is terminal, otherwise typed busy with all ownership retained. */
        [[nodiscard]] Result<void> Close();

    private:
        std::unique_ptr<Impl> impl_;
    };
}  // namespace Horo::Application
