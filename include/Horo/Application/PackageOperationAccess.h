#pragma once

/** @file PackageOperationAccess.h @brief Project-bound commands and immutable observations for package clients. */

#include "Horo/Application/PackageOperationTypes.h"
#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Foundation/Result.h"

#include <memory>
#include <span>

namespace Horo::Application {
    /** @brief Commands and observations attached to one host-owned project package service.
     * @details Clients call these methods on the service's composition lane. Project preparation, trust approval,
     * lifecycle pumping, and drain remain with the host.
     */
    class IPackageOperationAccess {
    public:
        virtual ~IPackageOperationAccess() = default;

        /** @brief Starts exact locked restore; never changes requested dependencies or activates code.
         * @param cancellation Parent operation cancellation. @return New operation or typed admission failure. */
        [[nodiscard]] virtual Result<PackageOperationId> Restore(const CancellationToken &cancellation = {}) = 0;

        /** @brief Restores the exact current host request then installs its complete graph on owned I/O work.
         * @param cancellation Parent operation cancellation. @return New operation or typed missing graph/busy failure. */
        [[nodiscard]] virtual Result<PackageOperationId> Install(const CancellationToken &cancellation = {}) = 0;

        /** @brief Restores/installs missing current availability, then queues explicit selection for the host safe point; trust remains
         * external.
         * @param enabled Exact installed package descriptor identities. @param cancellation Parent cancellation.
         * @return New operation or typed validation/admission failure. */
        [[nodiscard]] virtual Result<PackageOperationId> Activate(std::span<const Packages::EnabledPackageExtension> enabled,
                                                                  const CancellationToken &cancellation = {}) = 0;

        /** @brief Queues an explicit role-aware selection through the same restore/install and activation operation.
         * @param enabled Exact package/descriptor/module/role identities with required or optional policy.
         * @param cancellation Parent cancellation.
         * @return New operation or typed admission failure. Lifecycle selects the owning hosts and enforces trust at the safe point.
         */
        [[nodiscard]] virtual Result<PackageOperationId> ActivateModules(std::span<const Packages::EnabledPackageModule> enabled,
                                                                         const CancellationToken &cancellation = {}) = 0;

        /** @brief Queues withdrawal of the current composition without uninstalling content or changing trust.
         * @param cancellation Parent cancellation. @return New operation or typed admission failure. */
        [[nodiscard]] virtual Result<PackageOperationId> Disable(const CancellationToken &cancellation = {}) = 0;

        /** @brief Returns the current operation projection without inventing an operation or mutating authorities.
         * @return Current retained operation, empty before admission, or typed owner-lane failure. */
        [[nodiscard]] virtual Result<std::optional<PackageOperationSnapshot>> Current() const = 0;

        /** @brief Returns the immutable precomputed plan, with evidence status separate from actual installed/active state.
         * @return Owning read-only plan or typed missing-evidence/owner-lane failure. */
        [[nodiscard]] virtual Result<std::shared_ptr<const PackagePlanSnapshot>> Plan() const = 0;

        /** @brief Previews withdrawal of one package from the current exact locked graph.
         * @param package Package from the displayed lock. @return Read-only graph impacts or a stale/missing evidence failure. */
        [[nodiscard]] virtual Result<Packages::PackageRemovalGraphPreview> PreviewRemoval(const Packages::HoroPackageId &package) const = 0;

        /** @brief Previews withdrawal from the locked graph and reports native owners observed on the composition lane.
         * @param package Package from the displayed lock.
         * @return Read-only graph and lifetime evidence or a stale/missing evidence failure.
         * @details The preview is a point-in-time observation. A mutation must independently recheck native owners and project references.
         */
        [[nodiscard]] virtual Result<PackageRemovalPreview> InspectRemoval(const Packages::HoroPackageId &package) const = 0;

        /** @brief Submits explicitly confirmed package removal against a currently displayed plan.
         * @param package Direct dependency selected in the preview.
         * @param reviewed Exact immutable plan held when the caller showed the preview.
         * @param cancellation Parent I/O stop token.
         * @return Operation ID or typed admission error. Success revokes further mutations on the old plan.
         */
        [[nodiscard]] virtual Result<PackageOperationId> Remove(const Packages::HoroPackageId &package,
                                                                const std::shared_ptr<const PackagePlanSnapshot> &reviewed,
                                                                const CancellationToken &cancellation = {}) = 0;

        /** @brief Requests cooperative cancellation of one exact current operation.
         * @param operation Expected operation identity. @return Success or typed stale/owner failure. */
        [[nodiscard]] virtual Result<void> RequestCancel(PackageOperationId operation) = 0;
    };
}  // namespace Horo::Application
