#include "NetworkAdmissionProductTestSupport.h"

#include <thread>

namespace Horo::Network {
    using namespace AdmissionTests;

    template <typename Capture>
    concept BypassesProductAdmissionCapture =
        requires(const NetworkAdmissionPolicy &policy, NetworkAdmissionProviders providers,
                 std::shared_ptr<const MessageCodecRegistry> codecs) { Capture{{}, policy, providers, codecs, {}}; };
    static_assert(!BypassesProductAdmissionCapture<Application::Internal::NetworkProductAdmission>);

    TEST_CASE("Actual product admission contains standard and nonstandard foreign provider exceptions without granting gameplay",
              "[integration][network][mode][admission]") {
        if constexpr (!HORO_TEST_PHYSICS_NATIVE)
            SKIP("Canonical Physics is required for the actual product worlds.");
        constexpr std::array sites{ProviderThrowSite::Entropy, ProviderThrowSite::Channel,    ProviderThrowSite::Certificate,
                                   ProviderThrowSite::Peer,    ProviderThrowSite::Credential, ProviderThrowSite::Key,
                                   ProviderThrowSite::Proof};
        for (const bool nonstandard : {false, true}) {
            for (const auto site : sites) {
                CAPTURE(nonstandard, static_cast<int>(site));
                ProductPair pair;
                pair.authorities[0]->throwSite = site;
                pair.authorities[0]->throwNonStandard = nonstandard;
                pair.Start();
                pair.Frames();
                CHECK(pair.hosts[1]->Role(NetworkModeWorldKind::Client, Runtime::SceneRuntimeId{1702}).HasError());
                CHECK(pair.handlers[0]->calls == 0);
                CHECK(pair.handlers[1]->calls == 0);
                CHECK_FALSE(pair.link->ends[0].open);
            }
        }
    }

    TEST_CASE("Throwing transport retirement retains the original canonical terminal and performs cleanup once",
              "[integration][network][mode][admission]") {
        if constexpr (!HORO_TEST_PHYSICS_NATIVE)
            SKIP("Canonical Physics is required for the actual product worlds.");
        for (const bool nonstandard : {false, true}) {
            ProductPair pair;
            pair.Start();
            pair.Frames();
            pair.Gameplay(1);
            pair.Frames(1);
            auto peer = pair.handlers[1]->lastSession.lock();
            REQUIRE(peer);
            auto worldOwner = pair.owners[1]->sessions->WorldBinding().lock();
            REQUIRE(worldOwner);
            const auto closesBeforeRetirement = pair.link->ends[1].closes;
            pair.link->ends[1].throwClose = true;
            pair.link->ends[1].throwCloseNonStandard = nonstandard;
            pair.owners[1]->sessionSource->Advance(Duration::FromNanoseconds(400));
            pair.Frames(1);
            REQUIRE(peer->Terminal());
            CHECK(peer->Terminal()->kind == PeerSessionTerminalKind::CredentialExpired);
            const auto closes = pair.link->ends[1].closes;
            REQUIRE(closes == closesBeforeRetirement + 1);
            const auto tick = pair.owners[1]->sessionClock->PollTick();
            REQUIRE(tick.HasValue());
            REQUIRE(worldOwner->Reconcile(tick.Value()).HasValue());
            CHECK(pair.link->ends[1].closes == closes);  // Repeated world retirement never takes native cleanup ownership.
            CHECK(worldOwner->Role(NetworkModeWorldKind::Client, Runtime::SceneRuntimeId{1702}).HasError());
            pair.hosts[1]->Shutdown();
            pair.hosts[1]->Shutdown();
            CHECK(pair.link->ends[1].closes == closes);
            CHECK(pair.link->ends[1].shutdowns == 1);
            CHECK_FALSE(pair.link->ends[1].open);
            CHECK(peer->Terminal()->kind == PeerSessionTerminalKind::CredentialExpired);
            CHECK_FALSE(pair.hosts[1]->Role(NetworkModeWorldKind::Client, Runtime::SceneRuntimeId{1702}).HasValue());
        }
    }

    namespace {
        constexpr Runtime::SceneRuntimeId ServerScene{1701};

        void ListenerEvent(ProductPair &pair, NetworkTransportEventKind kind, std::uint32_t generation = 1) {
            REQUIRE(pair.link->Queue(0, {.kind = kind, .listener = ListenerHandle::Create(0, generation).Value()}).HasValue());
            REQUIRE(pair.hosts[0]->RunFrame().HasValue());
        }
    }  // namespace

    TEST_CASE("Failure to start the actual listener leaves terminal health without readiness", "[integration][network][health]") {
        if constexpr (!HORO_TEST_PHYSICS_NATIVE)
            SKIP("Canonical Physics is required for the actual product worlds.");
        ProductPair pair;
        pair.Capture(0);
        pair.link->ends[0].failInitialize = true;
        auto created = pair.Create(0);
        REQUIRE(created.HasValue());
        auto &server = *created.Value();
        REQUIRE(server.ServerHealth(ServerScene));
        CHECK(server.ServerHealth(ServerScene)->alive);
        CHECK_FALSE(server.ServerHealth(ServerScene)->ready);
        CHECK(server.Startup().HasError());
        const auto report = server.ServerHealth(ServerScene);
        REQUIRE(report);
        CHECK_FALSE(report->alive);
        CHECK_FALSE(report->accepting);
        CHECK(report->unhealthy);
    }

    TEST_CASE("Product server readiness requires the current listener policy and committed authority", "[integration][network][health]") {
        if constexpr (!HORO_TEST_PHYSICS_NATIVE)
            SKIP("Canonical Physics is required for the actual product worlds.");
        ProductPair pair;
        SECTION("transport qualification cannot advertise gameplay") {
            pair.Start(false);
            ListenerEvent(pair, NetworkTransportEventKind::ListenerReady);
            CHECK_FALSE(pair.hosts[0]->ServerHealth(ServerScene)->ready);
            return;
        }
        pair.Start();
        auto &server = *pair.hosts[0];
        REQUIRE(server.ServerHealth(ServerScene));
        CHECK(server.ServerHealth(ServerScene)->alive);
        CHECK_FALSE(server.ServerHealth(ServerScene)->ready);
        ListenerEvent(pair, NetworkTransportEventKind::ListenerReady, 2);
        CHECK_FALSE(server.ServerHealth(ServerScene)->ready);
        ListenerEvent(pair, NetworkTransportEventKind::ListenerReady);
        const auto report = server.ServerHealth(ServerScene);
        REQUIRE(report);
        REQUIRE(report->authority);
        CHECK(report->ready);
        CHECK(report->accepting);
        CHECK_FALSE(report->unhealthy);
        CHECK_FALSE(server.ServerHealth(Runtime::SceneRuntimeId{123})->ready);
        CHECK_FALSE(pair.hosts[1]->ServerHealth(ServerScene)->ready);
        SECTION("signalled shutdown revokes acceptance before teardown") {
            bool reportVisible{};
            std::thread signal([&] {
                reportVisible = server.ServerHealth(ServerScene).has_value();
                server.RequestShutdown();
            });
            signal.join();
            CHECK_FALSE(reportVisible);
            CHECK_FALSE(server.ServerHealth(ServerScene)->accepting);
            CHECK(server.ServerHealth(ServerScene)->draining);
        }
        SECTION("travel withdraws the old readiness publication") {
            const std::array replacement{World(NetworkModeWorldKind::AuthorityServer, 1777)};
            REQUIRE(server.RequestTravel(replacement).HasValue());
            CHECK_FALSE(server.ServerHealth(ServerScene)->ready);
            CHECK_FALSE(server.BeginServerDrain(*report->authority, 25));
        }
        SECTION("terminal listener failure cannot be undone by late readiness") {
            ListenerEvent(pair, NetworkTransportEventKind::Failed);
            ListenerEvent(pair, NetworkTransportEventKind::ListenerReady);
            CHECK(server.ServerHealth(ServerScene)->unhealthy);
            CHECK_FALSE(server.ServerHealth(ServerScene)->ready);
        }
        server.Shutdown();
        const auto stopped = server.ServerHealth(ServerScene);
        REQUIRE(stopped);
        CHECK_FALSE(stopped->alive);
        CHECK_FALSE(stopped->accepting);
        CHECK_FALSE(stopped->draining);
    }

    TEST_CASE("A failed drain clock sample withdraws readiness before the next frame", "[integration][network][health]") {
        if constexpr (!HORO_TEST_PHYSICS_NATIVE)
            SKIP("Canonical Physics is required for the actual product worlds.");
        ProductPair pair;
        pair.Start();
        ListenerEvent(pair, NetworkTransportEventKind::ListenerReady);
        pair.Frames();
        auto &server = *pair.hosts[0];
        const auto ready = server.ServerHealth(ServerScene);
        REQUIRE(ready);
        REQUIRE(ready->authority);
        REQUIRE(ready->accepting);
        REQUIRE_FALSE(server.BeginServerDrain(*ready->authority, 21));
        REQUIRE(server.ServerHealth(ServerScene)->accepting);

        pair.owners[0]->sessionSource->Advance(Duration::FromNanoseconds(-1));
        REQUIRE_FALSE(server.BeginServerDrain(*ready->authority, 25));
        const auto failed = server.ServerHealth(ServerScene);
        REQUIRE(failed);
        CHECK(failed->alive);
        CHECK(failed->unhealthy);
        CHECK_FALSE(failed->ready);
        CHECK_FALSE(failed->accepting);
        CHECK_FALSE(failed->authority);
        CHECK(failed->deadline == 0);
        CHECK_FALSE(server.BeginServerDrain(*ready->authority, 26));
        server.Shutdown();
        CHECK(server.ServerHealth(ServerScene)->unhealthy);
        CHECK_FALSE(server.ServerHealth(ServerScene)->alive);
    }

    TEST_CASE("Draining during admission prevents publication of the pending client", "[integration][network][health]") {
        if constexpr (!HORO_TEST_PHYSICS_NATIVE)
            SKIP("Canonical Physics is required for the actual product worlds.");
        ProductPair pair;
        pair.Start();
        ListenerEvent(pair, NetworkTransportEventKind::ListenerReady);
        auto &server = *pair.hosts[0];
        auto &client = *pair.hosts[1];
        const auto report = server.ServerHealth(ServerScene);
        REQUIRE(report);
        REQUIRE(report->authority);
        REQUIRE(report->peers == 1);
        REQUIRE(server.BeginServerDrain(*report->authority, 25));
        for (int i = 0; i < 8; ++i) {
            REQUIRE(client.RunFrame().HasValue());
            CHECK(client.Role(NetworkModeWorldKind::Client, Runtime::SceneRuntimeId{1702}).HasError());
            if (server.RunFrame().HasError())
                break;
        }
        CHECK_FALSE(server.ServerHealth(ServerScene)->alive);
        CHECK(server.ServerHealth(ServerScene)->forced == 0);
        CHECK_FALSE(pair.link->ends[0].open);
    }

    TEST_CASE("A generation-scoped server drain excludes late arrivals and bounds established work", "[integration][network][health]") {
        if constexpr (!HORO_TEST_PHYSICS_NATIVE)
            SKIP("Canonical Physics is required for the actual product worlds.");
        ProductPair pair;
        pair.Start();
        ListenerEvent(pair, NetworkTransportEventKind::ListenerReady);
        pair.Frames();
        auto &server = *pair.hosts[0];
        const auto report = server.ServerHealth(ServerScene);
        REQUIRE(report);
        REQUIRE(report->authority);
        REQUIRE(report->peers == 1);
        auto stale = *report->authority;
        ++stale.hostGeneration;
        CHECK_FALSE(server.BeginServerDrain(stale, 25));
        CHECK_FALSE(server.BeginServerDrain(*report->authority, 21));
        REQUIRE(server.BeginServerDrain(*report->authority, 25));
        CHECK_FALSE(server.BeginServerDrain(*report->authority, 26));
        CHECK_FALSE(server.ServerHealth(ServerScene)->accepting);
        CHECK(server.ServerHealth(ServerScene)->draining);
        const std::array replacement{World(NetworkModeWorldKind::AuthorityServer, 1777)};
        CHECK(server.RequestTravel(replacement).HasError());
        const auto late = ConnectionHandle::Create(4, 1).Value();
        REQUIRE(
            pair.link
                ->Queue(0,
                        {.kind = NetworkTransportEventKind::Accepted, .listener = ListenerHandle::Create(0, 1).Value(), .connection = late})
                .HasValue());
        REQUIRE(server.RunFrame().HasValue());
        CHECK(pair.link->ends[0].lastOtherClosed == late);
        CHECK(server.ServerHealth(ServerScene)->peers == 1);
        SECTION("graceful disconnect") {
            REQUIRE(
                pair.link->Queue(0, {.kind = NetworkTransportEventKind::Closed, .connection = pair.link->ends[0].connection}).HasValue());
            REQUIRE(server.RunFrame().HasValue());
            CHECK(server.RunFrame().HasError());
            CHECK(server.ServerHealth(ServerScene)->forced == 0);
        }
        SECTION("admission clock rollback") {
            pair.owners[0]->sessionSource->Advance(Duration::FromNanoseconds(-1));
            CHECK(server.RunFrame().HasError());
            CHECK(server.ServerHealth(ServerScene)->unhealthy);
            CHECK(server.ServerHealth(ServerScene)->forced == 1);
        }
        SECTION("deadline") {
            pair.owners[0]->sessionSource->Advance(Duration::FromNanoseconds(3));
            CHECK(server.RunFrame().HasError());
            CHECK(server.ServerHealth(ServerScene)->forced == 1);
        }
        server.Shutdown();
        CHECK_FALSE(server.ServerHealth(ServerScene)->alive);
        CHECK(server.ServerHealth(ServerScene)->deadline == 25);
        CHECK(pair.link->ends[0].shutdowns == 1);
    }
}  // namespace Horo::Network
