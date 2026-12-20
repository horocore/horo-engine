#include "Horo/Network/NetworkTargetCapabilities.h"

#include "NetworkTargetTransport.h"

#include <algorithm>
#include <optional>

namespace Horo::Network {
    namespace {
        using enum NetworkTargetCapabilityKind;
        using enum NetworkTargetFailureReason;
        // Both failure and remediation define None; import only the used remediations.
        using NetworkTargetRemediation::ChooseSupportedHost;
        using NetworkTargetRemediation::ConfigureProject;
        using NetworkTargetRemediation::CorrectInput;
        using NetworkTargetRemediation::InstallTarget;
        using NetworkTargetRemediation::RebuildPackage;
        using NetworkTargetRemediation::RefreshSnapshot;
        using NetworkTargetRemediation::SelectAvailableCapability;
        using NetworkTargetRemediation::UpgradeProtocol;
        using NetworkTargetRemediation::WaitForRestart;

        constexpr auto AllRoles = static_cast<std::uint32_t>(NetworkProjectRoleSet::Standalone | NetworkProjectRoleSet::Client |
                                                             NetworkProjectRoleSet::ListenServer | NetworkProjectRoleSet::DedicatedServer);
        constexpr auto AllPlatforms = (std::uint32_t{1} << static_cast<std::uint8_t>(NetworkTargetPlatform::Count)) - 1;

        bool ValidRoles(const NetworkProjectRoleSet roles) {
            return (static_cast<std::uint32_t>(roles) & ~AllRoles) == 0;
        }

        bool HasNetworkRoles(const NetworkProjectRoleSet roles) {
            using enum NetworkProjectRole;
            return ContainsNetworkProjectRole(roles, Client) || ContainsNetworkProjectRole(roles, ListenServer) ||
                   ContainsNetworkProjectRole(roles, DedicatedServer);
        }

        bool ValidProtocol(const NetworkProjectProtocolPolicy &protocol) {
            return protocol.protocol.IsValid() && protocol.supportedVersions.IsValid() && protocol.schemaFingerprint != 0;
        }

        bool SameProtocol(const NetworkProjectProtocolPolicy &left, const NetworkProjectProtocolPolicy &right,
                          const ProtocolVersion selected) {
            return left.protocol == right.protocol && left.schemaFingerprint == right.schemaFingerprint &&
                   left.supportedVersions.Contains(selected) && right.supportedVersions.Contains(selected);
        }

        /** @brief Validate the active prefix before indexing either package record. */
        bool ValidProviders(const std::array<NetworkPackagedTransport, MaximumNetworkTargetProviders> &providers, std::size_t count) {
            if (count > providers.size())
                return false;
            for (std::size_t index = 0; index < count; ++index) {
                const auto &provider = providers[index];
                if (!provider.id.IsValid() || provider.allowedPlatforms == 0 || (provider.allowedPlatforms & ~AllPlatforms) != 0 ||
                    !ValidateTransportCapabilities(provider.capabilities))
                    return false;
                for (std::size_t earlier = 0; earlier < index; ++earlier) {
                    if (providers[earlier].id == provider.id)
                        return false;
                }
            }
            return true;
        }

        /** @brief An excluded runtime cannot publish a protocol or a provider. */
        bool ValidRuntimePolicy(const NetworkProductCapabilityManifest &product) {
            if (product.includesNetworkRuntime)
                return ValidProtocol(product.protocol);
            return !HasNetworkRoles(product.supportedRoles) && product.providerCount == 0 &&
                   product.protocol == NetworkProjectProtocolPolicy{};
        }

        bool ValidManifest(const NetworkProductCapabilityManifest &product) {
            return product.contractVersion == NetworkProductCapabilityManifest::CurrentContractVersion && product.build.IsValid() &&
                   product.revision.IsValid() && product.platform < NetworkTargetPlatform::Count && ValidRoles(product.supportedRoles) &&
                   product.profile.IsValid() && product.profileRevision.IsValid() && ValidRuntimePolicy(product) &&
                   ValidProviders(product.providers, product.providerCount);
        }

        bool ValidInventory(const NetworkTargetPackageInventory &inventory) {
            return inventory.build.IsValid() && inventory.platform < NetworkTargetPlatform::Count && ValidRoles(inventory.supportedRoles) &&
                   ValidProviders(inventory.providers, inventory.providerCount);
        }

        /** @brief Validate inert host facts without treating temporary lack of an owner pump as malformed evidence. */
        bool ValidHostProvider(const NetworkHostTransportFact &provider) {
            if (!provider.id.IsValid() || (provider.installed && !ValidateTransportCapabilities(provider.capabilities)) ||
                (provider.hostSupported && !provider.installed) || (provider.configured && !provider.installed))
                return false;
            const auto &stream = provider.cooperativeStream;
            return !stream || (stream->protocol.IsValid() && stream->versions.IsValid());
        }

        bool ValidHost(const NetworkTargetHostFacts &host) {
            if (!host.revision.IsValid() || host.platform >= NetworkTargetPlatform::Count || !ValidRoles(host.supportedRoles) ||
                host.providerCount > MaximumNetworkTargetProviders ||
                (HasNetworkRoles(host.supportedRoles) && !ValidProtocol(host.protocol)))
                return false;
            for (std::size_t index = 0; index < host.providerCount; ++index) {
                const auto &provider = host.providers[index];
                if (!ValidHostProvider(provider))
                    return false;
                for (std::size_t earlier = 0; earlier < index; ++earlier) {
                    if (host.providers[earlier].id == provider.id)
                        return false;
                }
            }
            return true;
        }

        const NetworkPackagedTransport *FindProduct(const NetworkProductCapabilityManifest &product, const NetworkTransportProviderId id) {
            for (std::size_t index = 0; index < product.providerCount; ++index) {
                if (product.providers[index].id == id)
                    return &product.providers[index];
            }
            return nullptr;
        }

        const NetworkHostTransportFact *FindHost(const NetworkTargetHostFacts &host, const NetworkTransportProviderId id) {
            for (std::size_t index = 0; index < host.providerCount; ++index) {
                if (host.providers[index].id == id)
                    return &host.providers[index];
            }
            return nullptr;
        }

        const NetworkPackagedTransport *FindInventory(const NetworkTargetPackageInventory &inventory, const NetworkTransportProviderId id) {
            for (std::size_t index = 0; index < inventory.providerCount; ++index) {
                if (inventory.providers[index].id == id)
                    return &inventory.providers[index];
            }
            return nullptr;
        }

        NetworkTargetAssessment Reject(NetworkTargetAssessment assessment, const NetworkTargetDiagnostic diagnostic) {
            assessment.diagnostic = diagnostic;
            return assessment;
        }

        void AddProvider(NetworkTargetCapabilityMatrix &matrix, const NetworkTransportProviderId id, const bool packaged,
                         const NetworkHostTransportFact *host, const NetworkTargetRequirements &requirements,
                         const NetworkTargetSelection &selection) {
            if (!id.IsValid())
                return;
            for (std::size_t index = 0; index < matrix.providerCount; ++index) {
                if (matrix.providers[index].id == id)
                    return;
            }
            auto &status = matrix.providers[matrix.providerCount++];
            status = {id,
                      packaged,
                      host != nullptr && host->installed,
                      host != nullptr && host->hostSupported,
                      host != nullptr && host->configured,
                      requirements.requiredProvider == id,
                      selection.provider == id};
        }

        NetworkTargetCapabilityMatrix MakeMatrix(const NetworkProjectSettings &project, const NetworkProductCapabilityManifest &product,
                                                 const NetworkTargetPackageInventory &inventory, const NetworkTargetHostFacts &host,
                                                 const NetworkTargetRequirements &requirements, const NetworkTargetSelection &selection) {
            NetworkTargetCapabilityMatrix matrix{};
            matrix.build = product.build;
            matrix.productRevision = product.revision;
            matrix.hostRevision = host.revision;
            matrix.projectRevision = project.Revision();
            for (std::size_t index = 0; index < matrix.roles.size(); ++index) {
                const auto role = static_cast<NetworkProjectRole>(index);
                matrix.roles[index] = {role, ContainsNetworkProjectRole(inventory.supportedRoles, role),
                                       ContainsNetworkProjectRole(host.supportedRoles, role),
                                       ContainsNetworkProjectRole(requirements.requiredRoles, role), selection.role == role};
            }
            for (std::size_t index = 0; index < product.providerCount; ++index)
                AddProvider(matrix, product.providers[index].id, FindInventory(inventory, product.providers[index].id) != nullptr,
                            FindHost(host, product.providers[index].id), requirements, selection);
            for (std::size_t index = 0; index < host.providerCount; ++index)
                AddProvider(matrix, host.providers[index].id, FindInventory(inventory, host.providers[index].id) != nullptr,
                            &host.providers[index], requirements, selection);
            for (std::size_t index = 0; index < inventory.providerCount; ++index)
                AddProvider(matrix, inventory.providers[index].id, true, FindHost(host, inventory.providers[index].id), requirements,
                            selection);
            AddProvider(matrix, selection.provider, FindInventory(inventory, selection.provider) != nullptr,
                        FindHost(host, selection.provider), requirements, selection);
            AddProvider(matrix, requirements.requiredProvider, FindInventory(inventory, requirements.requiredProvider) != nullptr,
                        FindHost(host, requirements.requiredProvider), requirements, selection);
            matrix.packagePlatformMatches = inventory.platform == product.platform;
            matrix.hostPlatformMatches = host.platform == product.platform;
            matrix.packageRuntimePresent = inventory.includesNetworkRuntime;
            matrix.hostRuntimeInstalled = host.networkRuntimeInstalled;
            matrix.protocolPackaged =
                selection.protocolVersion.IsValid() && SameProtocol(project.Protocol(), inventory.protocol, selection.protocolVersion);
            matrix.protocolHostSupported =
                selection.protocolVersion.IsValid() && SameProtocol(project.Protocol(), host.protocol, selection.protocolVersion);
            matrix.protocolProjectRequired = selection.role != NetworkProjectRole::Standalone && ValidProtocol(project.Protocol());
            matrix.protocolSelected = selection.protocolVersion.IsValid();
            return matrix;
        }

        using Rejection = std::optional<NetworkTargetAssessment>;

        Rejection CheckPackageInventory(const NetworkTargetAssessment &assessment, const NetworkProductCapabilityManifest &product,
                                        const NetworkTargetPackageInventory &inventory) {
            if (inventory.build != product.build)
                return Reject(assessment, {PackageInventory, PackageMismatch, RebuildPackage});
            if (inventory.platform != product.platform)
                return Reject(assessment, {Platform, PackageMismatch, RebuildPackage, NetworkProjectRole::Count, {}, {}, product.platform});
            for (const auto &role : assessment.matrix.roles) {
                if (ContainsNetworkProjectRole(product.supportedRoles, role.role) != role.packaged)
                    return Reject(assessment, {Role, PackageMismatch, RebuildPackage, role.role});
            }
            if (inventory.includesNetworkRuntime != product.includesNetworkRuntime)
                return Reject(assessment, {NetworkRuntime, PackageMismatch, RebuildPackage});
            if (inventory.protocol != product.protocol)
                return Reject(assessment,
                              {Protocol, PackageMismatch, RebuildPackage, NetworkProjectRole::Count, {}, product.protocol.protocol});
            for (std::size_t index = 0; index < product.providerCount; ++index) {
                const auto *actual = FindInventory(inventory, product.providers[index].id);
                if (!actual || *actual != product.providers[index])
                    return Reject(assessment,
                                  {Provider, PackageMismatch, RebuildPackage, NetworkProjectRole::Count, product.providers[index].id});
            }
            for (std::size_t index = 0; index < inventory.providerCount; ++index) {
                if (!FindProduct(product, inventory.providers[index].id))
                    return Reject(assessment,
                                  {Provider, PackageMismatch, RebuildPackage, NetworkProjectRole::Count, inventory.providers[index].id});
            }
            return std::nullopt;
        }

        Rejection CheckPublication(const NetworkTargetAssessment &assessment, const NetworkProjectSettings &project,
                                   const NetworkProductCapabilityManifest &product, const NetworkTargetPackageInventory &inventory,
                                   const NetworkTargetHostFacts &host, const NetworkTargetSelection &selection) {
            if (selection.lifecycle != NetworkTargetLifecycle::Active)
                return Reject(assessment, {Lifecycle, selection.lifecycle == NetworkTargetLifecycle::Cancelling ? Cancelled : ShuttingDown,
                                           WaitForRestart});
            if (selection.expectedBuild != product.build || selection.expectedProductRevision != product.revision ||
                selection.expectedHostRevision != host.revision || selection.expectedProjectRevision != project.Revision())
                return Reject(assessment, {Lifecycle, Stale, RefreshSnapshot});
            if (const auto failed = CheckPackageInventory(assessment, product, inventory))
                return failed;
            if (host.platform != product.platform)
                return Reject(assessment,
                              {Platform, HostUnsupported, ChooseSupportedHost, NetworkProjectRole::Count, {}, {}, product.platform});
            if (project.Profile().id != product.profile || project.Profile().revision != product.profileRevision)
                return Reject(assessment, {ProjectProfile, Stale, RebuildPackage});
            return std::nullopt;
        }

        /** @brief Validate every mandatory role before considering provider-specific restrictions. */
        Rejection CheckRequiredRoles(const NetworkTargetAssessment &assessment, const NetworkProjectSettings &project) {
            for (const auto &role : assessment.matrix.roles) {
                if (!role.projectRequired)
                    continue;
                if (!ContainsNetworkProjectRole(project.SupportedRoles(), role.role))
                    return Reject(assessment, {Role, ProjectUnavailable, ConfigureProject, role.role});
                if (!role.packaged)
                    return Reject(assessment, {Role, NotPackaged, RebuildPackage, role.role});
                if (!role.hostSupported)
                    return Reject(assessment, {Role, HostUnsupported, ChooseSupportedHost, role.role});
            }
            return std::nullopt;
        }

        Rejection CheckRequirements(const NetworkTargetAssessment &assessment, const NetworkProjectSettings &project,
                                    const NetworkProductCapabilityManifest &product, const NetworkTargetHostFacts &host,
                                    const NetworkTargetRequirements &requirements) {
            if (const auto failed = CheckRequiredRoles(assessment, project))
                return failed;
            if (!requirements.requiredProvider.IsValid())
                return std::nullopt;
            if (!FindProduct(product, requirements.requiredProvider))
                return Reject(assessment,
                              {Provider, NotPackaged, RebuildPackage, NetworkProjectRole::Count, requirements.requiredProvider});
            const auto *requiredHost = FindHost(host, requirements.requiredProvider);
            if (!requiredHost || !requiredHost->installed)
                return Reject(assessment,
                              {Provider, NotInstalled, InstallTarget, NetworkProjectRole::Count, requirements.requiredProvider});
            if (!requiredHost->hostSupported)
                return Reject(assessment,
                              {Provider, HostUnsupported, ChooseSupportedHost, NetworkProjectRole::Count, requirements.requiredProvider});
            if (requiredHost->cooperativeStream) {
                for (const auto role : {NetworkProjectRole::ListenServer, NetworkProjectRole::DedicatedServer}) {
                    if (ContainsNetworkProjectRole(requirements.requiredRoles, role))
                        return Reject(assessment, {Provider, HostUnsupported, ChooseSupportedHost, role, requirements.requiredProvider});
                }
            }
            return std::nullopt;
        }

        Rejection CheckSelectedRole(const NetworkTargetAssessment &assessment, const NetworkProjectSettings &project,
                                    const NetworkProductCapabilityManifest &product, const NetworkTargetHostFacts &host,
                                    const NetworkTargetSelection &selection) {
            const auto role = selection.role;
            if (!ContainsNetworkProjectRole(project.SupportedRoles(), role))
                return Reject(assessment, {Role, ProjectUnavailable, ConfigureProject, role});
            if (!ContainsNetworkProjectRole(product.supportedRoles, role))
                return Reject(assessment, {Role, NotPackaged, RebuildPackage, role});
            if (!ContainsNetworkProjectRole(host.supportedRoles, role))
                return Reject(assessment, {Role, HostUnsupported, ChooseSupportedHost, role});
            return std::nullopt;
        }

        /** @brief Only ordered reliable messages are usable on this profile. A send cannot promise an independent deadline. */
        bool OrderedStreamOnly(const TransportCapabilities &capabilities) {
            return capabilities.delivery[static_cast<std::size_t>(DeliveryPolicy::ReliableOrdered)] == TransportSupport::Available &&
                   std::ranges::count(capabilities.delivery, TransportSupport::Available) == 1 &&
                   capabilities.deadlines != TransportSupport::Available;
        }

        /** @brief Apply explicit restrictions for this provider in addition to the product-wide protocol and project policy. */
        Rejection CheckCooperativeStream(const NetworkTargetAssessment &assessment, const NetworkPackagedTransport &packaged,
                                         const NetworkHostTransportFact &installed, const NetworkTargetSelection &selection,
                                         ProtocolId protocol) {
            if (!installed.cooperativeStream)
                return std::nullopt;
            const auto &stream = *installed.cooperativeStream;
            if (selection.role != NetworkProjectRole::Client || !stream.ownerPumpAvailable)
                return Reject(assessment, {Provider, HostUnsupported, ChooseSupportedHost, selection.role, selection.provider});
            if (stream.protocol != protocol || !stream.versions.Contains(selection.protocolVersion))
                return Reject(assessment, {Protocol, Incompatible, UpgradeProtocol, selection.role, selection.provider, protocol});
            if (!OrderedStreamOnly(packaged.capabilities))
                return Reject(assessment, {Provider, Incompatible, RebuildPackage, selection.role, selection.provider});
            if (!OrderedStreamOnly(installed.capabilities))
                return Reject(assessment, {Provider, Incompatible, SelectAvailableCapability, selection.role, selection.provider});
            return std::nullopt;
        }

        /** @brief Check both provider descriptions against the same explicit project requirements before activation. */
        Rejection CheckProviderCapabilities(const NetworkTargetAssessment &assessment, const NetworkProjectSettings &project,
                                            const NetworkPackagedTransport &packaged, const NetworkHostTransportFact &installed,
                                            const NetworkTargetSelection &selection) {
            const auto role = selection.role;
            if (!installed.configured || project.Transport().requirement != NetworkProjectTransportRequirement::Required)
                return Reject(assessment, {Provider, ProjectUnavailable, ConfigureProject, role, selection.provider});
            if (!Detail::TransportMeetsProject(packaged.capabilities, project))
                return Reject(assessment, {Provider, Incompatible, RebuildPackage, role, selection.provider});
            if (!Detail::TransportMeetsProject(installed.capabilities, project))
                return Reject(assessment, {Provider, Incompatible, SelectAvailableCapability, role, selection.provider});
            return CheckCooperativeStream(assessment, packaged, installed, selection, project.Protocol().protocol);
        }

        Rejection CheckSelectedTransport(const NetworkTargetAssessment &assessment, const NetworkProjectSettings &project,
                                         const NetworkProductCapabilityManifest &product, const NetworkTargetHostFacts &host,
                                         const NetworkTargetSelection &selection) {
            const auto role = selection.role;
            const auto *packaged = FindProduct(product, selection.provider);
            if (!packaged)
                return Reject(assessment, {Provider, NotPackaged, RebuildPackage, role, selection.provider});
            if (!ContainsNetworkTargetPlatform(packaged->allowedPlatforms, product.platform))
                return Reject(assessment, {Platform, HostUnsupported, ChooseSupportedHost, role, selection.provider, {}, product.platform});
            const auto *installed = FindHost(host, selection.provider);
            if (!installed || !installed->installed)
                return Reject(assessment, {Provider, NotInstalled, InstallTarget, role, selection.provider});
            if (!installed->hostSupported)
                return Reject(assessment, {Provider, HostUnsupported, ChooseSupportedHost, role, selection.provider});
            return CheckProviderCapabilities(assessment, project, *packaged, *installed, selection);
        }

        /** @brief Reject unknown roles and lifecycle states before indexing the capability matrix. */
        bool ValidRequest(const NetworkTargetRequirements &requirements, const NetworkTargetSelection &selection) {
            return ValidRoles(requirements.requiredRoles) && selection.role < NetworkProjectRole::Count &&
                   selection.lifecycle < NetworkTargetLifecycle::Count;
        }

        /** @brief Require an installed network runtime and an explicit provider before transport lookup. */
        Rejection CheckRuntimeSelection(const NetworkTargetAssessment &assessment, const NetworkTargetPackageInventory &inventory,
                                        const NetworkTargetHostFacts &host, const NetworkTargetRequirements &requirements,
                                        const NetworkTargetSelection &selection) {
            if (!inventory.includesNetworkRuntime)
                return Reject(assessment, {NetworkRuntime, NotPackaged, RebuildPackage});
            if (!host.networkRuntimeInstalled)
                return Reject(assessment, {NetworkRuntime, NotInstalled, InstallTarget});
            if (!selection.provider.IsValid() || !selection.protocolVersion.IsValid())
                return Reject(assessment, {Input, Invalid, CorrectInput});
            if (requirements.requiredProvider.IsValid() && requirements.requiredProvider != selection.provider)
                return Reject(assessment,
                              {Provider, NotSelected, SelectAvailableCapability, selection.role, requirements.requiredProvider});
            return std::nullopt;
        }

        Rejection CheckSelectedProtocol(const NetworkTargetAssessment &assessment, const NetworkProjectSettings &project,
                                        const NetworkProductCapabilityManifest &product, const NetworkTargetHostFacts &host,
                                        const NetworkTargetSelection &selection) {
            if (!SameProtocol(project.Protocol(), product.protocol, selection.protocolVersion))
                return Reject(assessment,
                              {Protocol, Incompatible, RebuildPackage, selection.role, selection.provider, project.Protocol().protocol});
            if (!SameProtocol(project.Protocol(), host.protocol, selection.protocolVersion))
                return Reject(assessment,
                              {Protocol, Incompatible, UpgradeProtocol, selection.role, selection.provider, project.Protocol().protocol});
            return std::nullopt;
        }
    }  // namespace

    namespace Detail {
        bool ValidateNetworkProductCapabilityManifest(const NetworkProductCapabilityManifest &product) {
            return ValidManifest(product);
        }
    }  // namespace Detail

    /** @copydoc AssessNetworkTarget */
    NetworkTargetAssessment AssessNetworkTarget(const NetworkProjectSettings &project, const NetworkProductCapabilityManifest &product,
                                                const NetworkTargetPackageInventory &inventory, const NetworkTargetHostFacts &host,
                                                const NetworkTargetRequirements &requirements, const NetworkTargetSelection &selection) {
        NetworkTargetAssessment assessment{};
        if (!ValidManifest(product) || !ValidInventory(inventory) || !ValidHost(host) || !ValidRequest(requirements, selection))
            return Reject(assessment, {Input, Invalid, CorrectInput});

        assessment.matrix = MakeMatrix(project, product, inventory, host, requirements, selection);
        if (const auto failed = CheckPublication(assessment, project, product, inventory, host, selection))
            return *failed;
        if (const auto failed = CheckRequirements(assessment, project, product, host, requirements))
            return *failed;
        if (const auto failed = CheckSelectedRole(assessment, project, product, host, selection))
            return *failed;
        if (selection.role == NetworkProjectRole::Standalone) {
            if (selection.provider.IsValid() || selection.protocolVersion != ProtocolVersion{})
                return Reject(assessment, {Input, Invalid, CorrectInput});
            assessment.diagnostic.reason = NetworkTargetFailureReason::None;
            return assessment;
        }
        if (const auto failed = CheckRuntimeSelection(assessment, inventory, host, requirements, selection))
            return *failed;
        if (const auto failed = CheckSelectedTransport(assessment, project, product, host, selection))
            return *failed;
        if (const auto failed = CheckSelectedProtocol(assessment, project, product, host, selection))
            return *failed;
        assessment.diagnostic.reason = NetworkTargetFailureReason::None;
        return assessment;
    }
}  // namespace Horo::Network
