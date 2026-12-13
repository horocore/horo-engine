#pragma once
/** @file NetworkTransportPackage.h
 * @brief Host-approved transport binding for an exact, lifecycle-verified backend module.
 */
#include "Horo/Network/TransportBackendComposition.h"
#include "Horo/Packages/PackageModuleHost.h"

namespace Horo::Application {
    /** @brief One frozen adapter mapping supplied by the product host. Contains no provider-specific options. */
    struct NetworkTransportPackageBinding final {
        Packages::LockedPackageReference package;
        Sha256Digest archive;
        Packages::PackagePath descriptor;
        Packages::PackagePath artifact;
        std::string module;
        Packages::PackageVersion moduleVersion;
        Packages::PackagePlatform platform;
        Network::NetworkTargetPlatform target{Network::NetworkTargetPlatform::Count};
        Network::NetworkProjectRoleSet roles{};
        Network::NetworkProjectProtocolPolicy protocol;
        Network::NetworkTransportProviderId provider;
        Network::TransportBackendDescriptor backend;
    };

    /** @brief One owner-lane backend module host. Enabling registers a factory without selecting or starting it.
     * @details Supply this as the sole BackendCapability owner in a dedicated package composition.
     * Host factories and their captures must remain valid until this owner and any retiring receipts drain.
     */
    class NetworkTransportPackageHost final : public Packages::IPackageModuleHost {
    public:
        /** @brief Pin one trusted mapping without executing it. @param binding Approved target and host-linked adapter. */
        explicit NetworkTransportPackageHost(NetworkTransportPackageBinding binding);
        ~NetworkTransportPackageHost() override;
        NetworkTransportPackageHost(const NetworkTransportPackageHost &) = delete;
        NetworkTransportPackageHost &operator=(const NetworkTransportPackageHost &) = delete;
        /** @copydoc Packages::IPackageModuleHost::Identity */
        [[nodiscard]] std::string_view Identity() const noexcept override;
        /** @copydoc Packages::IPackageModuleHost::Supports */
        [[nodiscard]] bool Supports(Extensions::ExtensionModuleRole role) const noexcept override;
        /** @copydoc Packages::IPackageModuleHost::Activate */
        [[nodiscard]] Result<std::unique_ptr<Packages::IPackageModuleActivation>> Activate(
            const Packages::VerifiedPackageModule &module,
            std::span<const std::shared_ptr<Packages::IPackageModuleActivation>> dependencies,
            const CancellationToken &cancellation) override;

        /** @brief Read the admitted generation. @return Actual registered facts or unavailable before enablement or after retirement. */
        [[nodiscard]] Result<Network::NetworkTargetHostFacts> Facts() const;
        /** @brief Inspect activation independently of package enablement. @return Empty status when no live registration is available. */
        [[nodiscard]] Network::TransportBackendStatus Status() const noexcept;
        /** @brief Explicitly qualify and start the approved adapter. No fallback is attempted.
         * @param project Immutable project policy.
         * @param product Packaged protocol, role and provider capabilities.
         * @param inventory Verified linked inventory.
         * @param requirements Required roles and provider.
         * @param selection Exact chosen role, provider and revisions including the one obtained from Facts.
         * @return Success only while the same verified registration remains live.
         */
        [[nodiscard]] Result<void> Start(const Network::NetworkProjectSettings &project,
                                         const Network::NetworkProductCapabilityManifest &product,
                                         const Network::NetworkTargetPackageInventory &inventory,
                                         Network::NetworkTargetRequirements requirements, Network::NetworkTargetSelection selection);

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };
}  // namespace Horo::Application
