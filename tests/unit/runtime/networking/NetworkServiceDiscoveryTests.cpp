#include "Horo/Network/NetworkServiceDiscovery.h"
#include "NetworkSchemaTestSupport.h"

#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <type_traits>

namespace Horo::Network {
    namespace {
        using TestSupport::Id;
        using TestSupport::Manifest::Fixture;
        using TestSupport::RequireError;

        static_assert(!std::is_copy_constructible_v<NetworkServiceDiscovery>);
        static_assert(!std::is_convertible_v<NetworkDiscoveryTicketId, ConnectionHandle>);
        static_assert(!std::is_convertible_v<NetworkDiscoveryTicketId, PeerHandle>);

        /** @brief The approved client package and the installed adapter independently attest support. */
        NetworkDiscoveryTarget Target(const Fixture &fixture) {
            const auto service = Id<NetworkExternalServiceId>(31);
            constexpr NetworkDiscoveryCapabilities support{true, true, true, true};
            return {fixture.project,
                    fixture.product,
                    fixture.inventory,
                    fixture.host,
                    fixture.requirements,
                    fixture.selection,
                    {service, fixture.product.build, fixture.project.Fingerprint(), fixture.selection.provider, support},
                    {service, fixture.host.revision, support}};
        }

        NetworkDiscoveryTicket Ticket(std::uint64_t generation = 1) {
            return {Id<NetworkExternalServiceId>(31), Id<NetworkDiscoveryTicketId>(generation), NetworkDiscoveryRoute::Relay, true};
        }

        NetworkAddress Hint() {
            return NetworkAddress::Parse("127.0.0.1:31001").Value();
        }
    }  // namespace

    TEST_CASE("Version one direct client artifacts require no discovery adapter", "[network][discovery][migration]") {
        Fixture fixture;
        const auto project = SerializeNetworkProjectSettings(fixture.project);
        const auto product = SerializeNetworkProductCapabilityManifest(fixture.product).Value();
        fixture.project = NetworkProjectSettings::Create(ParseNetworkProjectSettings(project).Value()).Value();
        fixture.product = ParseNetworkProductCapabilityManifest(product).Value();
        REQUIRE(fixture.Assess().Admitted());

        NetworkServiceDiscovery slot;
        auto target = Target(fixture);
        target.packaged = {};
        target.installed = {};
        RequireError(slot.Begin(target, Ticket()), NetworkErrors::TransportCapabilityUnavailable);
        CHECK(slot.State() == NetworkDiscoveryState::Idle);
        CHECK(fixture.Assess().Admitted());
        CHECK(SerializeNetworkProjectSettings(fixture.project) == project);
        CHECK(SerializeNetworkProductCapabilityManifest(fixture.product).Value() == product);
    }

    TEST_CASE("Discovery requires independent package and host support for the requested route", "[network][discovery][package]") {
        Fixture fixture;
        auto target = Target(fixture);
        auto ticket = Ticket();
        SECTION("missing package") {
            target.packaged = {};
        }
        SECTION("missing adapter") {
            target.installed = {};
        }
        SECTION("different service") {
            target.installed.service = Id<NetworkExternalServiceId>(32);
        }
        SECTION("different build") {
            target.packaged.build = Id<NetworkProductBuildId>(101);
        }
        SECTION("different project") {
            target.packaged.project = {};
        }
        SECTION("different provider") {
            target.packaged.provider = Id<NetworkTransportProviderId>(8);
        }
        SECTION("stale registration") {
            target.installed.revision = Id<NetworkHostCapabilityRevision>(1);
        }
        SECTION("identity unavailable") {
            target.installed.capabilities.identity = false;
        }
        SECTION("no implicit relay fallback") {
            target.packaged.capabilities.relay = false;
        }
        SECTION("no traversal fallback") {
            ticket.route = NetworkDiscoveryRoute::NatTraversal;
            target.installed.capabilities.natTraversal = false;
        }
        SECTION("direct hint still requires discovery") {
            ticket.route = NetworkDiscoveryRoute::Direct;
            target.packaged.capabilities.discovery = false;
        }
        SECTION("unknown route") {
            ticket.route = static_cast<NetworkDiscoveryRoute>(255);
        }
        NetworkServiceDiscovery slot;
        RequireError(slot.Begin(target, ticket), NetworkErrors::TransportCapabilityUnavailable);
        CHECK(slot.State() == NetworkDiscoveryState::Idle);
    }

    TEST_CASE("Discovery cannot bypass target policy or revive a revoked request", "[network][discovery][policy]") {
        Fixture fixture;
        auto target = Target(fixture);
        NetworkServiceDiscovery slot;
        REQUIRE(slot.Begin(target, Ticket()).HasValue());
        SECTION("shutdown") {
            target.selection.lifecycle = NetworkTargetLifecycle::ShuttingDown;
        }
        SECTION("server cannot consume a client ticket") {
            target.selection.role = NetworkProjectRole::DedicatedServer;
        }
        SECTION("wrong required transport") {
            target.requirements.requiredProvider = Id<NetworkTransportProviderId>(8);
        }
        SECTION("invalid package") {
            fixture.inventory.providerCount = 0;
        }
        SECTION("host disabled transport") {
            fixture.host.providers[0].configured = false;
        }
        SECTION("changed project revision") {
            target.selection.expectedProjectRevision = {};
        }
        RequireError(slot.Resolve(target, Ticket(), Hint()), NetworkErrors::NetworkTargetManifestInvalid);
        CHECK(slot.State() == NetworkDiscoveryState::Rejected);
        RequireError(slot.Resolve(Target(fixture), Ticket(), Hint()), NetworkErrors::TransportCapabilityStale);
    }

    TEST_CASE("Discovery pins a qualified client through asynchronous completion", "[network][discovery]") {
        Fixture fixture;
        NetworkServiceDiscovery slot;
        REQUIRE(slot.Begin(Target(fixture), Ticket()).HasValue());
        SECTION("new admissible host revision") {
            fixture.host.revision = fixture.selection.expectedHostRevision = Id<NetworkHostCapabilityRevision>(3);
            REQUIRE(fixture.Assess().Admitted());
            RequireError(slot.Resolve(Target(fixture), Ticket(), Hint()), NetworkErrors::TransportCapabilityStale);
        }
        SECTION("changed valid requirements") {
            fixture.requirements.requiredProvider = {};
            REQUIRE(fixture.Assess().Admitted());
            RequireError(slot.Resolve(Target(fixture), Ticket(), Hint()), NetworkErrors::TransportCapabilityStale);
        }
        SECTION("invalid endpoint") {
            RequireError(slot.Resolve(Target(fixture), Ticket(), {}), NetworkErrors::NetworkAddressInvalid);
        }
        SECTION("relay removed") {
            auto target = Target(fixture);
            target.installed.capabilities.relay = false;
            RequireError(slot.Resolve(target, Ticket(), Hint()), NetworkErrors::TransportCapabilityUnavailable);
        }
        CHECK(slot.State() == NetworkDiscoveryState::Rejected);
    }

    TEST_CASE("Discovery cancels exactly one request and consumes only its replacement's hint", "[network][discovery][automation]") {
        Fixture fixture;
        const auto target = Target(fixture);
        NetworkServiceDiscovery slot;
        RequireError(slot.Begin(target, {}), NetworkErrors::IdentityInvalid);
        REQUIRE(slot.Begin(target, Ticket()).HasValue());
        RequireError(slot.Begin(target, Ticket(2)), NetworkErrors::TransportBackendConflict);
        CHECK_FALSE(slot.Cancel(Ticket(2)));
        REQUIRE(slot.Cancel(Ticket()));
        CHECK(slot.State() == NetworkDiscoveryState::Cancelled);
        CHECK_FALSE(slot.Cancel(Ticket()));
        RequireError(slot.Begin(target, Ticket()), NetworkErrors::TransportCapabilityStale);

        auto replacement = Ticket(std::numeric_limits<std::uint64_t>::max());
        replacement.route = NetworkDiscoveryRoute::NatTraversal;
        REQUIRE(slot.Begin(target, replacement).HasValue());
        RequireError(slot.Resolve(target, Ticket(), Hint()), NetworkErrors::TransportCapabilityStale);
        auto altered = replacement;
        altered.requiresIdentity = false;
        RequireError(slot.Resolve(target, altered, Hint()), NetworkErrors::TransportCapabilityStale);
        CHECK(slot.State() == NetworkDiscoveryState::Pending);
        const auto result = slot.Resolve(target, replacement, Hint());
        REQUIRE(result.HasValue());
        CHECK(result.Value() == Hint());
        CHECK(slot.State() == NetworkDiscoveryState::Resolved);
        RequireError(slot.Resolve(target, replacement, Hint()), NetworkErrors::TransportCapabilityStale);
        RequireError(slot.Begin(target, Ticket(1)), NetworkErrors::TransportCapabilityStale);
    }
}  // namespace Horo::Network
