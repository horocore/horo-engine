#include "Horo/Network/NetworkPhysicsPrediction.h"
#include "NetworkInputTestSupport.h"
#include "PhysicsStateWorldTestSupport.h"

namespace Horo::Network {
    namespace {
        using Physics::StateTest::Take;
        using TestSupport::RequireError;
        constexpr std::size_t Budget = 64U * 1024U * 1024U;

        /** @brief Separate local input rings and explicit ownership. No transport or wall-clock dependencies. */
        struct PredictionLink {
            NetworkInputGrant local = InputTest::Grant(ReplicationExecutionRole::AutonomousClient, 6);
            NetworkInputGrant remote = InputTest::Grant(ReplicationExecutionRole::AuthorityServer, 6);
            std::shared_ptr<ReplicationRoleState> role =
                std::make_shared<ReplicationRoleState>(Take(ReplicationRoleState::Create(local.binding)));
            std::shared_ptr<NetworkInputHistory> client =
                std::make_shared<NetworkInputHistory>(Take(NetworkInputHistory::CreateBound(local, {8, 4}, role)));
            NetworkInputHistory server = Take(NetworkInputHistory::Create(remote, {8, 4}));

            NetworkInputAcknowledgement Missing(Input::SimulationTick tick) {
                Take(server.Consume(remote, tick));
                std::array<std::byte, MaximumNetworkInputPacketBytes> bytes{};
                auto count = Take(server.EncodeAcknowledgement(remote, bytes));
                return Take(client->Acknowledge(local, std::span{bytes}.first(count)));
            }
        };

        struct PredictionWorld : PredictionLink {
            Physics::StateTest::WorldFixture fixture;
            NetworkPhysicsScope scope{local, fixture.world->Identity(), 7, Sha256Digest{{1}}, NetworkPredictionClosure::PhysicsOnly};
            std::unique_ptr<NetworkPhysicsPrediction> history;

            explicit PredictionWorld(NetworkPhysicsLimits limits = {2, Budget}) {
                static_cast<void>(fixture.Configure(4));
                history = Take(NetworkPhysicsPrediction::Create(scope, client, limits));
            }

            NetworkPhysicsEvidence Predict(Input::SimulationTick tick) {
                Take(client->Record(local, InputTest::Frame(tick)));
                fixture.Advance();
                return Take(history->Capture(scope, *fixture.world));
            }

            std::vector<std::byte> Bytes() {
                const auto snapshot = fixture.Capture();
                return {snapshot->Bytes().begin(), snapshot->Bytes().end()};
            }
        };
    }  // namespace

    TEST_CASE("An older correction cannot drop the pending local suffix", "[network][prediction]") {
        PredictionWorld link;
        auto &world = *link.fixture.world;
        const auto first = link.Predict(6);
        const auto bytes = link.Bytes();
        link.Predict(7);
        const NetworkPhysicsCorrection correction{link.scope, link.Missing(6), first.hash, bytes};
        const auto before = world.PublishedTick();
        RequireError(link.history->RestoreCurrent(link.scope, world, correction), NetworkErrors::MessageDeliveryOutOfOrder);
        CHECK(Physics::StateTest::SamePublication(before, world.PublishedTick()));
    }

    TEST_CASE("An exact latest authenticated receipt admits a single complete world correction", "[network][prediction]") {
        PredictionWorld link;
        auto &world = *link.fixture.world;
        const auto first = link.Predict(6);
        const auto bytes = link.Bytes();
        const NetworkPhysicsCorrection correction{link.scope, link.Missing(6), first.hash, bytes};
        const auto before = world.PublishedTick();
        REQUIRE(correction.receipt.correctionRequired);
        CHECK(Take(link.history->RestoreCurrent(link.scope, world, correction)).hash == first.hash);
        CHECK(world.PublishedTick().publicationRevision == before.publicationRevision + 1);
        CHECK(link.Bytes() == bytes);
        RequireError(link.history->RestoreCurrent(link.scope, world, correction), NetworkErrors::MessageDeliveryDuplicate);
        RequireError(link.history->Inspect(link.scope, 6), NetworkErrors::MessageDeliveryExpired);
        CHECK(link.Predict(7).tick == 7);
    }

    TEST_CASE("A prediction correction rejects incomplete snapshots and foreign provenance before publication", "[network][prediction]") {
        PredictionWorld link;
        auto &world = *link.fixture.world;
        const auto previous = link.Bytes();
        const auto first = link.Predict(6);
        const auto bytes = link.Bytes();
        const NetworkPhysicsCorrection valid{link.scope, link.Missing(6), first.hash, bytes};
        const auto before = world.PublishedTick();
        auto reject = [&](auto bad) {
            CHECK(link.history->RestoreCurrent(link.scope, world, bad).HasError());
            CHECK(Physics::StateTest::SamePublication(before, world.PublishedTick()));
        };
        auto bad = valid;
        ++bad.scope.sceneGeneration;
        reject(bad);
        bad = valid;
        bad.scope.grant.admission = TestSupport::Session(77);
        reject(bad);
        bad = valid;
        bad.scope.world = {};
        reject(bad);
        bad = valid;
        bad.scope.descriptor = {};
        reject(bad);
        bad = valid;
        bad.hash = {};
        reject(bad);
        bad = valid;
        bad.canonical = bad.canonical.first(bytes.size() - 1);
        bad.hash = ComputeSha256(bad.canonical);
        reject(bad);
        bad.canonical = previous;
        bad.hash = ComputeSha256(previous);
        reject(bad);
        PredictionLink foreign;
        Take(foreign.client->Record(foreign.local, InputTest::Frame(6)));
        bad = valid;
        bad.receipt = foreign.Missing(6);
        reject(bad);
        CancellationSource stop;
        stop.RequestCancellation();
        RequireError(link.history->RestoreCurrent(link.scope, world, valid, stop.Token()), NetworkErrors::ReplicationWorldCancelled);
        CHECK(link.Bytes() == bytes);
        REQUIRE(link.role->Shutdown().HasValue());
        reject(valid);
        CHECK(link.history->Inspect(link.scope, 6).HasError());
    }

    TEST_CASE("World history bounds retained leases and expires records at scene and ring boundaries", "[network][prediction]") {
        PredictionWorld link;
        auto unsupported = link.scope;
        unsupported.closure = NetworkPredictionClosure::Composite;
        REQUIRE(NetworkPhysicsPrediction::Create(unsupported, link.client, {1, Budget}).HasError());
        auto small = Take(NetworkPhysicsPrediction::Create(link.scope, link.client, {1, 1}));
        const auto first = link.Predict(6);
        CHECK(first.bytes > 1);
        RequireError(small->Capture(link.scope, *link.fixture.world), NetworkErrors::ReplicationCapacityExceeded);
        const auto second = link.Predict(7);
        CHECK(Take(link.history->Inspect(link.scope, 6)).hash == first.hash);
        link.Predict(8);
        RequireError(link.history->Inspect(link.scope, 6), NetworkErrors::MessageDeliveryExpired);
        CHECK(Take(link.history->Inspect(link.scope, 7)).hash == second.hash);
        auto replaced = link.scope;
        ++replaced.sceneGeneration;
        RequireError(link.history->Inspect(replaced, 7), NetworkErrors::ReplicationWorldStale);
        link.history->Shutdown();
        link.history->Shutdown();
        CHECK(link.history->Inspect(link.scope, 8).HasError());
        CHECK(link.client->PredictionPosition(link.local).HasValue());
    }

    TEST_CASE("Replacing the ledger in place cannot reactivate earlier prediction evidence", "[network][prediction]") {
        PredictionWorld link;
        link.Predict(6);
        auto old = std::move(*link.client);
        *link.client = Take(NetworkInputHistory::CreateBound(link.local, {8, 4}, link.role));
        Take(link.client->Record(link.local, InputTest::Frame(6)));
        RequireError(link.history->Inspect(link.scope, 6), NetworkErrors::ReplicationWorldStale);
        CHECK(old.PredictionPosition(link.local).HasValue());
    }
}  // namespace Horo::Network
