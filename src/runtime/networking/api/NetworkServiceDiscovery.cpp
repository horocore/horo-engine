#include "Horo/Network/NetworkServiceDiscovery.h"

#include "Horo/Network/NetworkErrors.h"

namespace Horo::Network {
    namespace {
        /** @brief Require every requested capability independently in the package and live host. */
        bool Supports(const NetworkDiscoveryCapabilities &capabilities, const NetworkDiscoveryTicket &ticket) noexcept {
            if (!capabilities.discovery || (ticket.requiresIdentity && !capabilities.identity))
                return false;
            switch (ticket.route) {
                case NetworkDiscoveryRoute::Direct:
                    return true;
                case NetworkDiscoveryRoute::Relay:
                    return capabilities.relay;
                case NetworkDiscoveryRoute::NatTraversal:
                    return capabilities.natTraversal;
            }
            return false;
        }

        /** @brief Only a qualified client can ask for a remote endpoint. Never activate a transport here. */
        bool ClientTarget(const NetworkDiscoveryTarget &target) {
            return target.selection.role == NetworkProjectRole::Client &&
                   AssessNetworkTarget(target.project, target.product, target.inventory, target.host, target.requirements, target.selection)
                       .Admitted();
        }

        /** @brief Reject cross-build, cross-project and cross-provider service substitution. */
        bool Bound(const NetworkDiscoveryTarget &target, const NetworkDiscoveryTicket &ticket) noexcept {
            const auto &package = target.packaged;
            return package.service == ticket.service && target.installed.service == ticket.service &&
                   package.build == target.product.build && package.project == target.project.Fingerprint() &&
                   package.provider == target.selection.provider && target.installed.revision == target.host.revision;
        }

        /** @brief Recheck policy and capabilities at both edges of the asynchronous operation. */
        Result<void> Validate(const NetworkDiscoveryTarget &target, const NetworkDiscoveryTicket &ticket) {
            if (!ClientTarget(target))
                return Result<void>::Failure(MakeError(NetworkErrors::NetworkTargetManifestInvalid));
            if (!Bound(target, ticket) || !Supports(target.packaged.capabilities, ticket) ||
                !Supports(target.installed.capabilities, ticket))
                return Result<void>::Failure(MakeError(NetworkErrors::TransportCapabilityUnavailable));
            return Result<void>::Success();
        }

        /** @brief A newly qualified target must start its own discovery, even when both targets are admissible. */
        bool SameSelection(const NetworkTargetSelection &left, const NetworkTargetSelection &right) noexcept {
            return left.expectedBuild == right.expectedBuild && left.expectedProductRevision == right.expectedProductRevision &&
                   left.expectedHostRevision == right.expectedHostRevision &&
                   left.expectedProjectRevision == right.expectedProjectRevision && left.provider == right.provider &&
                   left.protocolVersion == right.protocolVersion;
        }
    }  // namespace

    /** @copydoc NetworkServiceDiscovery::Begin */
    Result<void> NetworkServiceDiscovery::Begin(const NetworkDiscoveryTarget &target, NetworkDiscoveryTicket ticket) {
        if (state_ == NetworkDiscoveryState::Pending)
            return Result<void>::Failure(MakeError(NetworkErrors::TransportBackendConflict));
        if (!ticket.service.IsValid() || !ticket.generation.IsValid())
            return Result<void>::Failure(MakeError(NetworkErrors::IdentityInvalid));
        if (ticket.generation <= ticket_.generation)
            return Result<void>::Failure(MakeError(NetworkErrors::TransportCapabilityStale));
        if (auto result = Validate(target, ticket); result.HasError())
            return result;
        ticket_ = ticket;
        project_ = target.packaged.project;
        platform_ = target.product.platform;
        selection_ = target.selection;
        requirements_ = target.requirements;
        state_ = NetworkDiscoveryState::Pending;
        return Result<void>::Success();
    }

    /** @copydoc NetworkServiceDiscovery::Matches */
    bool NetworkServiceDiscovery::Matches(const NetworkDiscoveryTarget &target) const noexcept {
        return SameSelection(selection_, target.selection) && target.product.platform == platform_ && target.packaged.project == project_ &&
               target.requirements.requiredRoles == requirements_.requiredRoles &&
               target.requirements.requiredProvider == requirements_.requiredProvider;
    }

    /** @copydoc NetworkServiceDiscovery::Resolve */
    Result<NetworkAddress> NetworkServiceDiscovery::Resolve(const NetworkDiscoveryTarget &target, NetworkDiscoveryTicket ticket,
                                                            const NetworkAddress &hint) {
        using Outcome = Result<NetworkAddress>;
        if (state_ != NetworkDiscoveryState::Pending || ticket != ticket_)
            return Outcome::Failure(MakeError(NetworkErrors::TransportCapabilityStale));

        state_ = NetworkDiscoveryState::Rejected;
        if (auto result = Validate(target, ticket); result.HasError())
            return Outcome::Failure(result.ErrorValue());
        if (!Matches(target))
            return Outcome::Failure(MakeError(NetworkErrors::TransportCapabilityStale));
        if (!hint.IsValid())
            return Outcome::Failure(MakeError(NetworkErrors::NetworkAddressInvalid));
        state_ = NetworkDiscoveryState::Resolved;
        return Outcome::Success(hint);
    }

    /** @copydoc NetworkServiceDiscovery::Cancel */
    bool NetworkServiceDiscovery::Cancel(NetworkDiscoveryTicket ticket) noexcept {
        if (state_ != NetworkDiscoveryState::Pending || ticket != ticket_)
            return false;
        state_ = NetworkDiscoveryState::Cancelled;
        return true;
    }
}  // namespace Horo::Network
