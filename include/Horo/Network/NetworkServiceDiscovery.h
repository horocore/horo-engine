#pragma once

/**
 * @file NetworkServiceDiscovery.h
 * @brief Optional client discovery with host-owned external services and address-only results.
 */

#include "Horo/Network/NetworkTargetCapabilities.h"

namespace Horo::Network {
    namespace Detail {
        struct NetworkExternalServiceIdTag;
        struct NetworkDiscoveryTicketIdTag;
    }  // namespace Detail

    /** @brief Stable Horo reference to a service, independent of transport providers and platform user identities. */
    using NetworkExternalServiceId = Foundation::Detail::NonZeroId64<Detail::NetworkExternalServiceIdTag, NetworkErrors::IdentityInvalid>;
    /** @brief Strictly increasing host-issued request generation. Never a provider token or a peer identity. */
    using NetworkDiscoveryTicketId = Foundation::Detail::NonZeroId64<Detail::NetworkDiscoveryTicketIdTag, NetworkErrors::IdentityInvalid>;

    /** @brief Provider support only. No capability establishes a user identity or admits a session. */
    struct NetworkDiscoveryCapabilities final {
        bool discovery{};
        bool identity{};
        bool relay{};
        bool natTraversal{};
    };

    /** @brief Client discovery declaration supplied by the approved package owner for one project and transport. */
    struct NetworkDiscoveryBinding final {
        NetworkExternalServiceId service;
        NetworkProductBuildId build;
        NetworkProjectSettingsFingerprint project;
        NetworkTransportProviderId provider;
        NetworkDiscoveryCapabilities capabilities;
    };

    /** @brief Current installed service facts injected by the host. A missing service is unavailable. */
    struct NetworkDiscoveryHost final {
        NetworkExternalServiceId service;
        NetworkHostCapabilityRevision revision;
        NetworkDiscoveryCapabilities capabilities;
    };

    /** @brief Borrowed only for one call. Fresh package and host evidence are required again at completion. */
    struct NetworkDiscoveryTarget final {
        const NetworkProjectSettings &project;
        const NetworkProductCapabilityManifest &product;
        const NetworkTargetPackageInventory &inventory;
        const NetworkTargetHostFacts &host;
        NetworkTargetRequirements requirements;
        NetworkTargetSelection selection;
        NetworkDiscoveryBinding packaged;
        NetworkDiscoveryHost installed;
    };

    /** @brief Exactly one requested route, without implicit fallback. */
    enum class NetworkDiscoveryRoute : std::uint8_t {
        Direct,
        Relay,
        NatTraversal
    };

    /** @brief Correlates a provider completion to one host operation without exposing private platform data. */
    struct NetworkDiscoveryTicket final {
        NetworkExternalServiceId service;
        NetworkDiscoveryTicketId generation;
        NetworkDiscoveryRoute route{};
        bool requiresIdentity{};

        bool operator==(const NetworkDiscoveryTicket &) const noexcept = default;
    };

    /** @brief Independent of connection, authentication, game-session admission and local player state. */
    enum class NetworkDiscoveryState : std::uint8_t {
        Idle,
        Pending,
        Resolved,
        Cancelled,
        Rejected
    };

    /**
     * @brief Single owner-thread slot for a host adapter. Direct transport use needs no slot or service.
     * @details The host issues fresh generations across owner recreation and handles provider work and cancellation.
     * Only the exact pending ticket can complete. Failed revalidation retires the matching request.
     */
    class NetworkServiceDiscovery final {
    public:
        NetworkServiceDiscovery() = default;
        NetworkServiceDiscovery(const NetworkServiceDiscovery &) = delete;
        NetworkServiceDiscovery &operator=(const NetworkServiceDiscovery &) = delete;

        /** @brief Validate the client target before dispatching external work. No provider is called.
         * @param target Current package, project and installed service evidence.
         * @param ticket New host-issued request with a strictly increasing generation.
         * @return Success when the host may dispatch this request, or a typed rejection.
         */
        [[nodiscard]] Result<void> Begin(const NetworkDiscoveryTarget &target, NetworkDiscoveryTicket ticket);
        /** @brief Consume one matching result. The host must still apply endpoint policy, connect and perform ordinary admission.
         * @param target Current evidence, checked against the original request.
         * @param ticket Exact pending operation supplied by the host.
         * @param hint Provider-suggested address.
         * @return Detached address or a typed error without starting a connection.
         */
        [[nodiscard]] Result<NetworkAddress> Resolve(const NetworkDiscoveryTarget &target, NetworkDiscoveryTicket ticket,
                                                     const NetworkAddress &hint);
        /** @brief Retire only the named pending request. A late cancellation cannot affect a replacement.
         * @param ticket Exact operation to retire.
         * @return True only for the first cancellation of the current pending request.
         */
        [[nodiscard]] bool Cancel(NetworkDiscoveryTicket ticket) noexcept;

        /** @brief Inspect this slot. @return Current or most recently admitted discovery state. */
        [[nodiscard]] NetworkDiscoveryState State() const noexcept {
            return state_;
        }

    private:
        /** @brief Match immutable source revisions after the current client assessment succeeds. */
        [[nodiscard]] bool Matches(const NetworkDiscoveryTarget &target) const noexcept;
        NetworkDiscoveryState state_{NetworkDiscoveryState::Idle};
        NetworkDiscoveryTicket ticket_{};
        NetworkProjectSettingsFingerprint project_{};
        NetworkTargetSelection selection_{};
        NetworkTargetRequirements requirements_{};
        NetworkTargetPlatform platform_{NetworkTargetPlatform::Count};
    };
}  // namespace Horo::Network
