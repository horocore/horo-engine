#include "Horo/Network/ServerHistoricalQuery.h"
#include "NetworkInputTestSupport.h"
#include "ReplicationCaptureTestSupport.h"

#include <array>
#include <thread>

namespace Horo::Network {
    namespace {
        using namespace CaptureTestSupport;
        using Input::SimulationTick;

        NetworkInputGrant Player(const ReplicationExecutionRole role) {
            auto grant = InputTest::Grant(role, 1);
            grant.binding.session = World().session;
            grant.binding.object = Object().object;
            grant.binding.schema = Object().provenance.schema;
            grant.binding.schemaVersion = Object().provenance.schemaVersion;
            return grant;
        }

        /** @brief Real role-bound server decisions, exact committed capture and a delayed one-frame channel. */
        struct QueryHost final {
            Fixture world{ReplicationCaptureLimits{.publicationMode = ReplicationCapturePublicationMode::ExactCommit}};
            NetworkInputGrant local = Player(ReplicationExecutionRole::AutonomousClient);
            NetworkInputGrant remote = Player(ReplicationExecutionRole::AuthorityServer);
            std::shared_ptr<ReplicationRoleState> role =
                std::make_shared<ReplicationRoleState>(ReplicationRoleState::Create(remote.binding).Value());
            NetworkInputHistory client = NetworkInputHistory::Create(local, {8, 1}).Value();
            NetworkInputHistory server = NetworkInputHistory::CreateBound(remote, {8, 1}, role).Value();
            std::unique_ptr<ServerHistoricalQuery> history = ServerHistoricalQuery::Create(server, remote, FieldIdValue(1), 4).Value();
            std::array<std::byte, MaximumNetworkInputPacketBytes> packet{};

            std::span<const std::byte> Send(const SimulationTick tick) {
                REQUIRE(client.Record(local, InputTest::Frame(tick)).HasValue());
                const auto encoded = client.EncodeBatch(local, tick, packet);
                REQUIRE(encoded.HasValue());
                return std::span{packet}.first(encoded.Value());
            }

            void Commit(const SimulationTick tick, const double value, const bool drop = false) {
                const auto payload = Send(tick);
                if (!drop)
                    REQUIRE(server.ReceiveBatch(remote, payload).Value() == 1);
                REQUIRE(server.Consume(remote, tick).Value().missing == drop);
                REQUIRE(world.Capture(tick, value).published == 1);
                REQUIRE(history->Retain(server, remote, *world.capture).HasValue());
                if (drop)
                    REQUIRE(server.ReceiveBatch(remote, payload).Value() == 0);
            }

            Result<HistoricalScalar> ReadAt(const SimulationTick tick) const {
                return history->Read(server, remote, tick);
            }
        };
    }  // namespace

    TEST_CASE("Historical query uses only committed scalars and never replays delayed or missing inputs", "[network][history]") {
        QueryHost host;
        RequireError(host.ReadAt(1), NetworkErrors::MessageDeliveryOutOfOrder);
        host.Commit(1, 10.0);
        host.Commit(2, 20.0, true);
        RequireError(host.ReadAt(1), NetworkErrors::ReplicationAuthorityDenied);
        host.Commit(3, 30.0);
        const auto live = host.world.Pin();
        const auto captures = host.world.owner->captures;
        auto historical = host.ReadAt(1).Value();
        CHECK(std::get<double>(historical) == 10.0);
        historical = 999.0;
        CHECK(std::get<double>(host.ReadAt(1).Value()) == 10.0);
        CHECK(std::get<double>(host.ReadAt(2).Value()) == 20.0);
        CHECK(host.world.Pin() == live);
        CHECK(host.world.owner->captures == captures);
        CHECK(std::get<double>(live->Fields().front().value) == 30.0);
        RequireError(host.ReadAt(3), NetworkErrors::MessageDeliveryOutOfOrder);
        RequireError(host.ReadAt(4), NetworkErrors::MessageDeliveryOutOfOrder);
        RequireError(host.ReadAt(0), NetworkErrors::MessageDeliveryExpired);
        RequireError(host.history->Retain(host.server, host.remote, *host.world.capture), NetworkErrors::MessageDeliveryOutOfOrder);
    }

    TEST_CASE("Historical ring expires at the exact budget and restarts empty after correction", "[network][history]") {
        QueryHost host;
        for (SimulationTick tick = 1; tick <= 4; ++tick)
            host.Commit(tick, static_cast<double>(tick));
        CHECK(std::get<double>(host.ReadAt(1).Value()) == 1.0);
        host.Commit(5, 5.0);
        RequireError(host.ReadAt(1), NetworkErrors::MessageDeliveryExpired);
        CHECK(std::get<double>(host.ReadAt(2).Value()) == 2.0);
        host.history.reset();
        host.history = ServerHistoricalQuery::Create(host.server, host.remote, FieldIdValue(1), 4).Value();
        host.Commit(6, 12.0);
        RequireError(host.ReadAt(5), NetworkErrors::MessageDeliveryExpired);
        host.Commit(7, 12.0);
        CHECK(std::get<double>(host.ReadAt(6).Value()) == 12.0);
    }

    TEST_CASE("Historical query setup requires explicit bounded server permission", "[network][history]") {
        QueryHost host;
        const auto field = FieldIdValue(1);
        auto unbound = NetworkInputHistory::Create(host.remote, {8, 1}).Value();
        RequireError(ServerHistoricalQuery::Create(unbound, host.remote, field, 2), NetworkErrors::ReplicationAuthorityDenied);
        RequireError(ServerHistoricalQuery::Create(host.client, host.local, field, 2), NetworkErrors::ReplicationAuthorityDenied);
        RequireError(ServerHistoricalQuery::Create(host.server, host.remote, {}, 2), NetworkErrors::ReplicationDescriptorInvalid);
        for (const auto window : {0U, 1U, 9U})
            RequireError(ServerHistoricalQuery::Create(host.server, host.remote, field, window), NetworkErrors::TransportBudgetInvalid);
        host.Commit(1, 4.0);
        auto absent = ServerHistoricalQuery::Create(host.server, host.remote, FieldIdValue(2), 2).Value();
        RequireError(absent->Retain(host.server, host.remote, *host.world.capture), NetworkErrors::ReplicationDescriptorInvalid);
    }

    TEST_CASE("Historical query revalidates exact admission ledger and committed world", "[network][history]") {
        QueryHost host;
        host.Commit(1, 10.0);
        host.Commit(2, 20.0);
        REQUIRE(host.ReadAt(1).HasValue());
        SECTION("Another ledger with the identical grant cannot authorize a query") {
            auto replacement = NetworkInputHistory::CreateBound(host.remote, {8, 1}, host.role).Value();
            RequireError(host.history->Read(replacement, host.remote, 1), NetworkErrors::ReplicationWorldStale);
        }
        SECTION("Reactivation changes the host admission") {
            host.remote.admission = Session(99);
            RequireError(host.ReadAt(1), NetworkErrors::ReplicationWorldStale);
        }
        SECTION("Only committed ownership transfer revokes historical permission") {
            auto next = host.remote.binding;
            next.autonomousOwner = Id<NetworkPeerId>(8);
            next.revision = Id<ReplicationRoleRevision>(6);
            REQUIRE(host.role->Stage({host.remote.binding.revision, next}).HasValue());
            CHECK(host.ReadAt(1).HasValue());
            REQUIRE(host.role->CommitAtSafePoint(next.revision).HasValue());
            RequireError(host.ReadAt(1), NetworkErrors::ReplicationWorldStale);
        }
        SECTION("A foreign coordinator cannot replace the original source at the next commit") {
            Fixture replacement;
            REQUIRE(replacement.Capture(3, 300.0).published == 1);
            REQUIRE(host.server.ReceiveBatch(host.remote, host.Send(3)).Value() == 1);
            REQUIRE_FALSE(host.server.Consume(host.remote, 3).Value().missing);
            RequireError(host.history->Retain(host.server, host.remote, *replacement.capture), NetworkErrors::ReplicationWorldStale);
            REQUIRE(host.world.Capture(3, 30.0).published == 1);
            REQUIRE(host.history->Retain(host.server, host.remote, *host.world.capture).HasValue());
            CHECK(std::get<double>(host.ReadAt(2).Value()) == 20.0);
        }
        SECTION("Role revocation denies further reads") {
            REQUIRE(host.role->Shutdown().HasValue());
            RequireError(host.ReadAt(1), NetworkErrors::ReplicationWorldStale);
        }
        SECTION("Mapping replacement invalidates weak capture evidence") {
            REQUIRE(host.world.lifecycle.RegisterObject(World().scene, World().session, Object(2)).HasValue());
            RequireError(host.ReadAt(1), NetworkErrors::ReplicationWorldStale);
        }
        SECTION("Capture shutdown releases every slot") {
            host.world.capture->Shutdown();
            CHECK(host.world.capture->CanReclaim());
            RequireError(host.ReadAt(1), NetworkErrors::ReplicationWorldStale);
        }
        SECTION("The next decision cannot use an old capture") {
            REQUIRE(host.server.ReceiveBatch(host.remote, host.Send(3)).Value() == 1);
            REQUIRE_FALSE(host.server.Consume(host.remote, 3).Value().missing);
            RequireError(host.ReadAt(1), NetworkErrors::MessageDeliveryOutOfOrder);
            RequireError(host.history->Retain(host.server, host.remote, *host.world.capture), NetworkErrors::ReplicationWorldStale);
        }
        SECTION("Wrong thread cannot revoke the owner") {
            bool refused{};
            std::thread other([&] {
                refused = host.ReadAt(1).HasError();
            });
            other.join();
            CHECK(refused);
            CHECK(host.ReadAt(1).HasValue());
        }
    }
}  // namespace Horo::Network
