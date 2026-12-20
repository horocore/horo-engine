#include "Horo/Network/NetworkPhysicsPrediction.h"
#include "NetworkInputTestSupport.h"
#include "PhysicsStateWorldTestSupport.h"
#include "PredictionTransportTestSupport.h"

#include <algorithm>
#include <cmath>
#include <thread>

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
        NetworkPhysicsCorrection correction{link.scope, link.Missing(6), first.hash, bytes};
        const auto before = world.PublishedTick();
        std::array<Physics::PhysicsStateSnapshotLease, 2> scratch;
        SECTION("complete correction") {}
        SECTION("no scratch slots remain for decoding") {
            for (auto &lease : scratch)
                lease = link.fixture.Capture();
            REQUIRE(world.CaptureState().HasError());
        }
        SECTION("the old payload is incomplete") {
            correction.canonical = correction.canonical.first(bytes.size() - 1);
            correction.hash = ComputeSha256(correction.canonical);
        }
        RequireError(link.history->RestoreCurrent(link.scope, world, correction), NetworkErrors::MessageDeliveryOutOfOrder);
        CHECK(Take(link.history->Inspect(link.scope, 6)).hash == first.hash);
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
        CHECK(Take(link.history->Inspect(link.scope, 6)).hash == first.hash);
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

    namespace {
        NetworkPhysicsLimits ReplayLimits() {
            return {3, Budget, NetworkPhysicsReplayLimits{Duration::FromNanoseconds(16'666'667), 2, 1, 2}};
        }

        /** @brief This qualified test projection depends only on the immutable command, never previous solver state. */
        Physics::PhysicsStructuralCommand Movement(Physics::BodyHandle body, const Input::GameplayInputFrame &input) {
            return {.order = {.simulationTick = input.tick,
                              .worldGeneration = body.world.Value(),
                              .sceneGeneration = 7,
                              .targetKind = Physics::PhysicsCommandTargetKind::Body,
                              .targetIdentity = body.slot.index + 1ULL,
                              .commandKind = Physics::PhysicsStructuralCommandKind::Change,
                              .source = Take(Physics::PhysicsCommandSourceId::Create(3)),
                              .sourceSequence = 1},
                    .bodyMutation = Physics::PhysicsBodyMutation{.body = body, .linearVelocity = Math::Vec3{input.moveX, input.moveY, 0}}};
        }

        void PredictMovement(PredictionWorld &link, Input::SimulationTick tick) {
            const auto input = InputTest::Frame(tick);
            const std::array commands{Movement(link.fixture.bodies[1].body, input)};
            Take(link.client->Record(link.local, input));
            auto &world = *link.fixture.world;
            REQUIRE(Take(world.QueueStructuralCommand(commands.front())).status == Physics::PhysicsCommandAdmissionStatus::Deferred);
            link.fixture.Advance();
            RequireError(link.history->Capture(link.scope, world), NetworkErrors::MessageDeliveryOutOfOrder);
            Take(link.history->Capture(link.scope, world, commands));
        }
    }  // namespace

    TEST_CASE("Delayed corrections replay the complete copied input suffix once and keep later receipts usable", "[network][prediction]") {
        PredictionWorld link(ReplayLimits());
        auto &world = *link.fixture.world;
        link.Predict(6);
        const auto first = link.Bytes();
        PredictMovement(link, 7);
        const auto second = link.Bytes();
        PredictMovement(link, 8);
        const auto expected = link.Bytes();
        const auto before = world.PublishedTick();
        NetworkPhysicsCorrection correction{link.scope, link.Missing(6), ComputeSha256(first), first};
        CancellationSource stop;
        stop.RequestCancellation();
        RequireError(link.history->Reconcile(link.scope, world, 1, correction, stop.Token()), NetworkErrors::ReplicationWorldCancelled);
        CHECK(Physics::StateTest::SamePublication(before, world.PublishedTick()));
        RequireError(link.history->Reconcile(link.scope, world, 1, correction), NetworkErrors::TransportBudgetCapacityExceeded);
        auto report = Take(link.history->Reconcile(link.scope, world, 2, correction));
        CHECK(report.outcome == NetworkPhysicsRecovery::Published);
        CHECK(report.authoritative == 6);
        CHECK(report.target == 8);
        CHECK(report.commands == 2);
        CHECK(world.PublishedTick().publicationRevision == before.publicationRevision + 1);
        CHECK(link.Bytes() == expected);
        RequireError(link.history->Inspect(link.scope, 7), NetworkErrors::MessageDeliveryExpired);
        RequireError(link.history->Reconcile(link.scope, world, 3, correction), NetworkErrors::MessageDeliveryDuplicate);
        correction = {link.scope, link.Missing(7), ComputeSha256(second), second};
        // The rejected duplicate must not consume this frame's one admitted replay.
        report = Take(link.history->Reconcile(link.scope, world, 3, correction));
        CHECK(report.outcome == NetworkPhysicsRecovery::Published);
        CHECK(report.commands == 1);
        CHECK(link.Bytes() == expected);
        correction = {link.scope, link.Missing(8), ComputeSha256(expected), expected};
        report = Take(link.history->Reconcile(link.scope, world, 5, correction));
        CHECK(report.commands == 0);
        CHECK(link.Bytes() == expected);
        CHECK(link.Predict(9).tick == 9);
    }

    TEST_CASE("Prediction recovery discards stale work without publishing a partial rewind", "[network][prediction]") {
        auto limits = ReplayLimits();
        auto reason = NetworkPhysicsRecovery::HistoryExpired;
        SECTION("An evicted authoritative tick needs a full resynchronization") {
            limits.checkpoints = 2;
            limits.replay->ticks = 1;
            limits.replay->totalCommands = 1;
        }
        SECTION("The complete suffix exceeds the presentation frame step allowance") {
            limits.replay->ticks = 1;
            limits.replay->totalCommands = 1;
            reason = NetworkPhysicsRecovery::TickLimit;
        }
        SECTION("Aggregate work admission precedes the first solver tick") {
            limits.replay->totalCommands = 1;
            reason = NetworkPhysicsRecovery::CommandLimit;
        }
        PredictionWorld link(limits);
        auto &world = *link.fixture.world;
        link.Predict(6);
        const auto first = link.Bytes();
        PredictMovement(link, 7);
        PredictMovement(link, 8);
        const auto before = world.PublishedTick();
        const auto expected = link.Bytes();
        const NetworkPhysicsCorrection correction{link.scope, link.Missing(6), ComputeSha256(first), first};
        const auto report = Take(link.history->Reconcile(link.scope, world, 1, correction));
        REQUIRE(report.outcome == reason);
        CHECK(report.commands == 0);
        CHECK(link.Bytes() == expected);
        CHECK(Physics::StateTest::SamePublication(before, world.PublishedTick()));
        CHECK(link.history->Reconcile(link.scope, world, 2, correction).HasError());
        CHECK(link.history->Inspect(link.scope, 8).HasError());
    }

    TEST_CASE("Replay budget recovery needs no free decoder slot", "[network][prediction]") {
        auto limits = ReplayLimits();
        limits.replay->totalCommands = 1;
        auto reason = NetworkPhysicsRecovery::CommandLimit;
        SECTION("tick limit") {
            limits.replay->ticks = 1;
            reason = NetworkPhysicsRecovery::TickLimit;
        }
        SECTION("aggregate command limit") {}
        PredictionWorld link(limits);
        auto &world = *link.fixture.world;
        link.Predict(6);
        const auto first = link.Bytes();
        PredictMovement(link, 7);
        PredictMovement(link, 8);
        const auto before = world.PublishedTick();
        const auto expected = link.Bytes();
        const auto scratch = link.fixture.Capture();
        REQUIRE(world.CaptureState().HasError());

        const NetworkPhysicsCorrection correction{link.scope, link.Missing(6), ComputeSha256(first), first};
        auto invalid = correction;
        invalid.hash = {};
        RequireError(link.history->Reconcile(link.scope, world, 1, invalid), NetworkErrors::MessageEnvelopeInvalid);
        RequireError(link.history->Reconcile(link.scope, world, 1, correction), NetworkErrors::TransportBudgetCapacityExceeded);
        CancellationSource stop;
        stop.RequestCancellation();
        RequireError(link.history->Reconcile(link.scope, world, 2, correction, stop.Token()), NetworkErrors::ReplicationWorldCancelled);
        REQUIRE(link.history->Inspect(link.scope, 8).HasValue());

        const auto result = link.history->Reconcile(link.scope, world, 3, correction);
        REQUIRE(result.HasValue());
        CHECK(result.Value().outcome == reason);
        CHECK(result.Value().authoritative == 6);
        CHECK(result.Value().target == 8);
        CHECK(result.Value().commands == 0);
        CHECK(Physics::StateTest::SamePublication(before, world.PublishedTick()));
        CHECK(link.history->Inspect(link.scope, 8).HasError());
        REQUIRE(scratch.IsValid());
        CHECK(link.Bytes() == expected);
    }

    TEST_CASE("Replay admission bounds command storage and rejects a different fixed quantum", "[network][prediction]") {
        auto limits = ReplayLimits();
        limits.replay->fixedDelta = Duration::FromNanoseconds(16'666'668);
        PredictionWorld link(limits);
        auto &world = *link.fixture.world;
        auto invalid = ReplayLimits();
        invalid.replay->ticks = 3;
        RequireError(NetworkPhysicsPrediction::Create(link.scope, link.client, invalid), NetworkErrors::TransportBudgetInvalid);
        invalid = ReplayLimits();
        invalid.bytes = 3 * sizeof(Physics::PhysicsStructuralCommand);
        RequireError(NetworkPhysicsPrediction::Create(link.scope, link.client, invalid), NetworkErrors::TransportBudgetInvalid);
        invalid = ReplayLimits();
        invalid.replay->commandsPerTick = NetworkPhysicsReplayLimits::MaximumCommandsPerTick + 1;
        RequireError(NetworkPhysicsPrediction::Create(link.scope, link.client, invalid), NetworkErrors::TransportBudgetInvalid);
        link.Predict(6);
        const auto first = link.Bytes();
        PredictMovement(link, 7);
        const auto before = world.PublishedTick();
        const auto expected = link.Bytes();
        const NetworkPhysicsCorrection correction{link.scope, link.Missing(6), ComputeSha256(first), first};
        REQUIRE(link.history->Reconcile(link.scope, world, 1, correction).HasError());
        CHECK(Physics::StateTest::SamePublication(before, world.PublishedTick()));
        CHECK(link.Bytes() == expected);
    }

    namespace {
        /** @brief Drain both channels while the simulation is paused. Only the first copy of each decision is accepted. */
        NetworkInputAcknowledgement DeliverDuplicates(PredictionWorld &link, DeterministicTransport &transport, ChannelId commands,
                                                      ChannelId receipts) {
            std::array<DeterministicTransportEvent, 4> events{};
            std::optional<NetworkInputAcknowledgement> ack;
            std::size_t batches{};
            std::size_t replies{};
            for (std::uint64_t clock = 2; clock <= 5; ++clock) {
                const auto count = Take(transport.Advance(clock, events));
                for (const auto &event : std::span{events}.first(count)) {
                    REQUIRE(clock >= 3);
                    REQUIRE(event.connection == link.local.connection);
                    if (event.channel == commands) {
                        REQUIRE(Take(link.server.ReceiveBatch(link.remote, event.payload)) == (batches ? 0 : 2));
                        ++batches;
                    } else {
                        REQUIRE(event.channel == receipts);
                        auto result = link.client->Acknowledge(link.local, event.payload);
                        if (ack)
                            RequireError(result, NetworkErrors::MessageDeliveryDuplicate);
                        else
                            ack = Take(std::move(result));
                        ++replies;
                    }
                }
            }
            REQUIRE(batches == 2);
            REQUIRE(replies == 2);
            REQUIRE(ack.has_value());
            REQUIRE(ack->correctionRequired);
            return *ack;
        }
    }  // namespace

    TEST_CASE("A lost movement followed by duplicated delayed receipts converges to the independent authority",
              "[network][prediction][qualification]") {
        PredictionWorld link(ReplayLimits());
        auto authority = Take(link.fixture.runtime->PrepareWorld(Physics::StateTest::StateWorldSettings(), {link.fixture.schema, 1, {}}));
        Physics::StateTest::Check(authority->Activate(Take(Physics::PhysicsWorldId::Create(71))));
        const auto layout = Physics::StateTest::PopulateStateWorld(*authority);
        const auto advance = [&](Input::SimulationTick tick) {
            Physics::StateTest::Check(authority->AdvanceFixedTick(
                {.simulationTick = tick, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)}));
        };
        for (Input::SimulationTick tick = 1; tick <= 5; ++tick)
            advance(tick);
        auto configuration = link.fixture.Configuration();
        configuration.bodies = layout.bodies;
        configuration.shapes = layout.shapes;
        Take(authority->ConfigureStateSnapshots(configuration));
        auto transport = InputTest::LinkWithLoss(link.local.connection.Slot() + 1U);
        REQUIRE(transport.Open(link.local.connection).HasValue());
        const auto commands = Take(ChannelId::Create(0, 2));
        const auto receipts = Take(ChannelId::Create(1, 2));
        std::array<std::byte, MaximumNetworkInputPacketBytes> bytes{};
        std::array<DeterministicTransportEvent, 4> events{};
        const auto send = [&](ChannelId channel, std::size_t count) {
            return Take(transport.Send(link.local.connection, channel, TransportTrafficClass::Reliable, 0, std::span{bytes}.first(count)))
                .outcome;
        };
        REQUIRE(Take(transport.Advance(1, events)) == 0);
        PredictMovement(link, 6);
        REQUIRE(send(commands, Take(link.client->EncodeBatch(link.local, 6, bytes))) == DeterministicSendOutcome::SimulatedLoss);
        const auto missing = Take(link.server.Consume(link.remote, 6));
        REQUIRE(missing.missing);
        advance(6);
        const auto confirmed = Take(authority->CaptureState());
        const auto hash = ComputeSha256(confirmed->Bytes());
        const auto predicted = Take(link.history->Inspect(link.scope, 6));
        REQUIRE(predicted.hash != hash);
        // This fixture declares the complete checkpoint as one field with the horizontal error of body 700 in metres.
        const auto horizontal = [](const Physics::PhysicsStateSnapshotLease &snapshot) {
            const auto bodies = snapshot->Solver().bodies;
            const auto body = std::ranges::find(bodies, 700, &Physics::PhysicsStateBody::id);
            REQUIRE(body != bodies.end());
            return static_cast<double>(body->centerOfMass[0]);
        };
        const auto error =
            static_cast<std::uint64_t>(std::llround(1'000'000.0 * std::abs(horizontal(link.fixture.Capture()) - horizontal(confirmed))));
        REQUIRE(error > 0);
        auto scenario = transport.Descriptor().scenario;
        ++scenario.revision;
        scenario.lossPerTenThousand = 0;
        scenario.duplicatePerTenThousand = 10000;
        REQUIRE(transport.ReplaceScenario(1, scenario).HasValue());
        REQUIRE(send(receipts, Take(link.server.EncodeAcknowledgement(link.remote, bytes))) ==
                DeterministicSendOutcome::ScheduledWithDuplicate);
        PredictMovement(link, 7);
        PredictMovement(link, 8);
        REQUIRE(send(commands, Take(link.client->EncodeBatch(link.local, 6, bytes))) == DeterministicSendOutcome::ScheduledWithDuplicate);
        const auto retained =
            predicted.bytes + Take(link.history->Inspect(link.scope, 7)).bytes + Take(link.history->Inspect(link.scope, 8)).bytes;
        CHECK(retained + 3 * sizeof(Physics::PhysicsStructuralCommand) <= Budget);
        const auto paused = link.fixture.world->PublishedTick();
        const auto ack = DeliverDuplicates(link, transport, commands, receipts);
        CHECK(Physics::StateTest::SamePublication(paused, link.fixture.world->PublishedTick()));
        for (Input::SimulationTick tick = 7; tick <= 8; ++tick) {
            const auto received = Take(link.server.Consume(link.remote, tick));
            REQUIRE_FALSE(received.missing);
            REQUIRE(Take(authority->QueueStructuralCommand(Movement(layout.bodies[1].body, received.frame))).status ==
                    Physics::PhysicsCommandAdmissionStatus::Deferred);
            advance(tick);
        }
        const auto expected = ComputeSha256(Take(authority->CaptureState())->Bytes());
        REQUIRE(ComputeSha256(link.Bytes()) != expected);
        const NetworkPhysicsCorrection correction{link.scope, ack, hash, confirmed->Bytes()};
        constexpr NetworkDiagnosticSource source{2, 7, 5, 7};
        NetworkDebugger debugger;
        REQUIRE(debugger.Begin(source, true));
        NetworkPredictionDiagnostics diagnostics{debugger, link.local};
        NetworkPhysicsDiagnosticTarget target{diagnostics, Take(FieldId::Create(23)), 0, error};
        bool admit = true;
        SECTION("An active canonical descriptor records the confirmed mismatch") {}
        SECTION("An invalid interval cannot delay or prevent correction") {
            target.previousSequence = 1;
            admit = false;
        }
        CancellationSource stop;
        stop.RequestCancellation();
        RequireError(link.history->Reconcile(link.scope, *link.fixture.world, 1, correction, stop.Token(), &target),
                     NetworkErrors::ReplicationWorldCancelled);
        REQUIRE(debugger.Publish(source, 1));
        REQUIRE(debugger.Snapshot().divergence.size == 0);
        const auto report = Take(link.history->Reconcile(link.scope, *link.fixture.world, 2, correction, {}, &target));
        CHECK(report.outcome == NetworkPhysicsRecovery::Published);
        CHECK(report.commands == 2);
        CHECK(link.fixture.world->PublishedTick().publicationRevision == paused.publicationRevision + 1);
        CHECK(ComputeSha256(link.Bytes()) == expected);
        REQUIRE(debugger.Publish(source, 2));
        const auto snapshot = debugger.Snapshot();
        REQUIRE(snapshot.divergence.size == (admit ? 1 : 0));
        if (admit) {
            const auto &record = snapshot.divergence.records.front();
            CHECK(record.comparison ==
                  NetworkPredictionComparison{6, target.field, NetworkPredictionCategory::Physics, predicted.hash, hash, error});
            CHECK(record.firstSequence == 1);
            CHECK(record.lastSequence == 1);
            CHECK(record.latestMissingTick == 6);
            CHECK(record.schema == link.local.binding.schema);
        }
    }

    TEST_CASE("An exact current correction retains only redacted field evidence beyond stream teardown",
              "[network][prediction][debugger]") {
        PredictionWorld link(ReplayLimits());
        auto &world = *link.fixture.world;
        const auto initial = link.fixture.Capture();
        link.fixture.Advance();
        const auto authoritative = link.Bytes();
        auto restore = Take(world.PrepareStateRestore(initial));
        Physics::StateTest::Check(restore.ValidatePublication());
        restore.Publish();
        PredictMovement(link, 6);
        const auto predicted = Take(link.history->Inspect(link.scope, 6));
        const NetworkPhysicsCorrection correction{link.scope, link.Missing(6), ComputeSha256(authoritative), authoritative};
        REQUIRE(correction.hash != predicted.hash);
        constexpr NetworkDiagnosticSource source{2, 7, 5, 7};
        NetworkDebugger debugger;
        REQUIRE(debugger.Begin(source, true));
        const NetworkPredictionDiagnostics diagnostics{debugger, link.local};
        // This fixture's field uses the absolute X velocity difference of the assigned movement command.
        const NetworkPhysicsDiagnosticTarget target{diagnostics, Take(FieldId::Create(24)), 0, 250'000};
        REQUIRE(Take(link.history->RestoreCurrent(link.scope, world, correction, {}, &target)).hash == predicted.hash);
        link.history->Shutdown();
        REQUIRE(link.client->Shutdown().HasValue());
        REQUIRE(debugger.Publish(source, 1));
        const auto saved = debugger.Snapshot();
        REQUIRE(saved.divergence.size == 1);
        CHECK(saved.divergence.records.front().comparison == NetworkPredictionComparison{6, target.field,
                                                                                         NetworkPredictionCategory::Physics, predicted.hash,
                                                                                         correction.hash, target.correctionMicrounits});
        CHECK(link.Bytes() == authoritative);
    }

    TEST_CASE("An ownership handoff returns every prediction snapshot slot to the successor", "[network][prediction][ownership]") {
        PredictionWorld link(ReplayLimits());
        link.Predict(6);
        link.Predict(7);
        const auto bytes = link.Bytes();
        const auto ack = link.Missing(6);
        auto successor = link.scope;
        auto &next = successor.grant.binding;
        next.role = ReplicationExecutionRole::SimulatedClient;
        next.autonomousOwner = TestSupport::Id<NetworkPeerId>(8);
        next.revision = TestSupport::Id<ReplicationRoleRevision>(6);
        REQUIRE(link.role->Stage({link.local.binding.revision, next}).HasValue());
        REQUIRE(link.history->RefreshAuthority().HasValue());
        bool rejected{};
        std::jthread foreign([&] {
            auto result = link.history->RefreshAuthority();
            rejected = result.HasError() && result.ErrorValue().code.Value() == NetworkErrors::ReplicationRoleWrongThread.code.Value();
            link.history->Shutdown();
        });
        foreign.join();
        REQUIRE(rejected);
        RequireError(link.history->Inspect(successor, 7), NetworkErrors::ReplicationWorldStale);
        REQUIRE(link.history->Inspect(link.scope, 7).HasValue());
        REQUIRE(ack.AcceptedFor(link.local, 0));
        REQUIRE(link.role->CommitAtSafePoint(next.revision).HasValue());
        CHECK_FALSE(ack.AcceptedFor(link.local, 0));
        SECTION("The host refreshes idle streams at the ownership fence") {
            RequireError(link.history->RefreshAuthority(), NetworkErrors::ReplicationWorldStale);
        }
        SECTION("A read against the new scope also retires the obsolete activation") {
            RequireError(link.history->Inspect(successor, 7), NetworkErrors::ReplicationWorldStale);
        }
        std::array<Physics::PhysicsStateSnapshotLease, 4> successorPool;
        for (auto &lease : successorPool)
            lease = link.fixture.Capture();
        CHECK(ComputeSha256(successorPool.front()->Bytes()) == ComputeSha256(bytes));
        RequireError(link.history->Inspect(link.scope, 7), NetworkErrors::ReplicationWorldStale);
        std::array<std::byte, MaximumNetworkInputPacketBytes> stale{};
        RequireError(link.client->EncodeBatch(link.local, 7, stale), NetworkErrors::MessageDeliveryTerminal);
        link.history->Shutdown();
    }
}  // namespace Horo::Network
