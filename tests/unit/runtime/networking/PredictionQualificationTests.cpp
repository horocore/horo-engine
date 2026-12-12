#include "AllocationProbe.h"
#include "Horo/Network/DeterministicTransport.h"
#include "Horo/Network/LocalCorrectionPresentation.h"
#include "Horo/Network/NetworkPredictionDiagnostics.h"
#include "Horo/Network/RemotePresentationBuffer.h"
#include "NetworkTestUtils.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <span>

namespace Horo::Network {
    namespace {
        using TestSupport::Id;
        using TestSupport::RequireError;
        constexpr NetworkInputLimits Limits{2, 2};

        /** @brief Peer-local admissions for a single authority-issued stream. */
        NetworkInputGrant PlayerGrant(bool local) {
            const auto player = Id<NetworkPeerId>(3);
            return {{Id<ReplicationRoleRevision>(5),
                     Id<NetworkSessionGeneration>(7),
                     NetworkObjectId::Create(Id<ReplicationAuthorityEpoch>(11), 9, 2).Value(),
                     Id<ReplicationSchemaId>(15),
                     {1, 0},
                     local ? ReplicationExecutionRole::AutonomousClient : ReplicationExecutionRole::AuthorityServer,
                     local ? std::optional{player} : std::nullopt,
                     player},
                    ConnectionHandle::Create(0, local ? 1 : 7).Value(),
                    TestSupport::Session(local ? 6 : 8),
                    local ? Id<NetworkPeerId>(13) : player,
                    Id<NetworkInputStreamId>(17),
                    TestSupport::WireIdentity<MessageSchemaId>(19),
                    41};
        }

        /** @brief Two channels on one simulated link carry commands and receipts in opposite directions. */
        DeterministicTransport LinkWithLoss() {
            return DeterministicTransport::Create({.mode = DeterministicTransportMode::Simulated,
                                                   .maximumScheduledDeliveries = 8,
                                                   .maximumPayloadBytes = MaximumNetworkInputPacketBytes,
                                                   .maximumChannels = 2,
                                                   .budgetCapacity = {1, 8, 4096},
                                                   .budgetPolicy = {.revision = 1,
                                                                    .maximumActiveConnections = 1,
                                                                    .maximumQueuedMessages = 8,
                                                                    .maximumQueuedBytes = 4096,
                                                                    .maximumQueuedMessagesPerConnection = 8,
                                                                    .maximumQueuedBytesPerConnection = 4096,
                                                                    .maximumMessagesPerTick = 8,
                                                                    .maximumBytesPerTick = 4096,
                                                                    .maximumMessagesPerConnectionPerTick = 8,
                                                                    .maximumBytesPerConnectionPerTick = 4096,
                                                                    .saturationGraceTicks = 2},
                                                   .scenario = {.revision = 1,
                                                                .seed = 137,
                                                                .latencyTicks = 3,
                                                                .jitterTicks = 1,
                                                                .lossPerTenThousand = 10000,
                                                                .maximumFragmentBytes = MaximumNetworkInputPacketBytes}})
                .Value();
        }

        /** @brief The test field is the canonical one-byte jump edge, independent of host struct layout. */
        Sha256Digest JumpDigest(const Input::GameplayInputFrame &frame) {
            const std::array edge{frame.jumpPressed ? std::byte{1} : std::byte{0}};
            return ComputeSha256(edge);
        }

        /** @brief Record delivery times in addition to validating the decisions and published evidence. */
        std::array<std::uint64_t, 4> RunLossTrace() {
            const auto local = PlayerGrant(true);
            const auto remote = PlayerGrant(false);
            auto client = NetworkInputHistory::Create(local, Limits).Value();
            auto server = NetworkInputHistory::Create(remote, Limits).Value();
            auto link = LinkWithLoss();
            REQUIRE(link.Open(local.connection).HasValue());
            const auto commands = ChannelId::Create(0, 2).Value();
            const auto receipts = ChannelId::Create(1, 2).Value();
            std::array<std::byte, MaximumNetworkInputPacketBytes> bytes{};
            std::array<DeterministicTransportEvent, 4> events{};
            REQUIRE(link.Advance(1, events).Value() == 0);
            Input::GameplayInputFrame jump{41};
            jump.jumpPressed = true;
            REQUIRE(client.Record(local, jump).Value() == NetworkInputRecordStatus::Queued);
            const auto send = [&](ChannelId channel, std::size_t count) {
                return link.Send(local.connection, channel, TransportTrafficClass::Reliable, 0, std::span{bytes}.first(count))
                    .Value()
                    .outcome;
            };
            REQUIRE(send(commands, client.EncodeBatch(local, 41, bytes).Value()) == DeterministicSendOutcome::SimulatedLoss);
            const auto decision = server.Consume(remote, 41).Value();
            REQUIRE(decision.missing);
            REQUIRE(decision.frame == Input::GameplayInputFrame{41});

            auto scenario = link.Descriptor().scenario;
            scenario.revision = 2;
            scenario.lossPerTenThousand = 0;
            scenario.duplicatePerTenThousand = 10000;
            REQUIRE(link.ReplaceScenario(1, scenario).HasValue());
            const Input::GameplayInputFrame next{42, 0.5F};
            REQUIRE(client.Record(local, next).Value() == NetworkInputRecordStatus::Queued);
            REQUIRE(send(commands, client.EncodeBatch(local, 41, bytes).Value()) == DeterministicSendOutcome::ScheduledWithDuplicate);
            REQUIRE(send(receipts, server.EncodeAcknowledgement(remote, bytes).Value()) ==
                    DeterministicSendOutcome::ScheduledWithDuplicate);

            std::array<std::uint64_t, 4> arrivals{};
            std::size_t delivered = 0;
            std::size_t batches = 0;
            std::optional<NetworkInputAcknowledgement> ack;
            for (std::uint64_t tick = 2; tick <= 5; ++tick) {
                const auto count = link.Advance(tick, events).Value();
                for (const auto &event : std::span{events}.first(count)) {
                    REQUIRE(event.kind == DeterministicTransportEventKind::Packet);
                    REQUIRE(event.connection == local.connection);
                    REQUIRE(tick >= 3);
                    REQUIRE(delivered < arrivals.size());
                    arrivals[delivered++] = tick;
                    if (event.channel == commands) {
                        const auto accepted = server.ReceiveBatch(remote, event.payload).Value();
                        REQUIRE(accepted == (batches == 0 ? 1 : 0));
                        ++batches;
                    } else {
                        REQUIRE(event.channel == receipts);
                        auto result = client.Acknowledge(local, event.payload);
                        if (ack)
                            RequireError(result, NetworkErrors::MessageDeliveryDuplicate);
                        else
                            ack = result.Value();
                    }
                }
            }
            REQUIRE(delivered == arrivals.size());
            REQUIRE(batches == 2);
            REQUIRE(ack.has_value());
            REQUIRE(ack->throughTick == decision.frame.tick);
            REQUIRE(ack->correctionRequired);
            REQUIRE(server.Consume(remote, 42).Value().frame == next);

            NetworkDebugger debugger;
            constexpr NetworkDiagnosticSource source{2, 4, 6, 8};
            REQUIRE(debugger.Begin(source, true));
            NetworkPredictionDiagnostics diagnostics{debugger, local};
            const NetworkPredictionComparison edge{jump.tick,        FieldId::Create(23).Value(), NetworkPredictionCategory::Gameplay,
                                                   JumpDigest(jump), JumpDigest(decision.frame),  1'000'000};
            REQUIRE(diagnostics.Observe(local, 0, *ack, edge));
            REQUIRE(debugger.Publish(source, 1));
            const auto report = debugger.Snapshot();
            REQUIRE(report.divergence.size == 1);
            const auto &record = report.divergence.records.front();
            CHECK(record.comparison == edge);
            CHECK(record.latestMissingTick == 41);
            CHECK(record.firstSequence == 1);
            CHECK(record.lastSequence == 1);

            // Tick 42 remains pending. Fill the freed slot, then exhaust the ledger while its receipt is in flight.
            const auto size = server.EncodeAcknowledgement(remote, bytes).Value();
            REQUIRE(send(receipts, size) == DeterministicSendOutcome::ScheduledWithDuplicate);
            REQUIRE(client.Record(local, {43}).Value() == NetworkInputRecordStatus::Queued);
            REQUIRE(client.Record(local, {44}).Value() == NetworkInputRecordStatus::ResyncRequired);
            REQUIRE(link.Close(local.connection).Value() == 2);
            REQUIRE(link.Advance(6, events).Value() == 1);
            REQUIRE(events.front().kind == DeterministicTransportEventKind::Disconnected);
            auto replacement = local;
            replacement.connection = local.connection.NextGeneration().Value();
            replacement.admission = TestSupport::Session(9);
            replacement.stream = Id<NetworkInputStreamId>(18);
            REQUIRE(link.Open(replacement.connection).HasValue());
            REQUIRE(link.Advance(10, events).Value() == 0);
            auto fresh = NetworkInputHistory::Create(replacement, Limits).Value();
            REQUIRE(fresh.Record(replacement, jump).Value() == NetworkInputRecordStatus::Queued);
            REQUIRE(fresh.Record(replacement, next).Value() == NetworkInputRecordStatus::Queued);
            RequireError(fresh.Acknowledge(replacement, std::span{bytes}.first(size)), NetworkErrors::ReplicationWorldStale);
            REQUIRE_FALSE(diagnostics.Observe(replacement, 0, *ack, edge));
            REQUIRE(fresh.EncodeBatch(replacement, 41, bytes).HasValue());
            return arrivals;
        }
    }  // namespace

    TEST_CASE("Impaired input retries, ACK evidence and reconnect reproduce across runs", "[network][prediction][qualification]") {
        const auto first = RunLossTrace();
        REQUIRE(first.front() < first.back());
        REQUIRE(RunLossTrace() == first);
    }

    TEST_CASE("Client receipt evidence adds fixed setup cost and never pins retired frames", "[network][prediction][qualification]") {
        namespace Probe = Tests::AllocationProbe;
        const auto local = PlayerGrant(true);
        const auto remote = PlayerGrant(false);
        std::optional<std::size_t> controlBytes;
        for (const auto window : {std::size_t{1}, Limits.window, MaximumNetworkInputWindow}) {
            auto server = NetworkInputHistory::Create(remote, {window, 1}).Value();
            std::array<std::byte, MaximumNetworkInputPacketBytes> bytes{};
            std::array<Probe::LiveAllocation, 4> storage{};
            Probe::Measurement setup, total;
            Probe::LiveMeasurement retired, released;
            bool valid{};
            {
                Probe::ScopedLiveMeasurement live{storage};
                Probe::ScopedMeasurement probe;
                auto client = NetworkInputHistory::Create(local, {window, 1}).Value();
                setup = probe.Snapshot();
                {
                    const auto recorded = client.Record(local, {41}).Value();
                    const auto sent = client.EncodeBatch(local, 41, bytes).Value();
                    const auto resent = client.EncodeBatch(local, 41, bytes).Value();
                    const auto admitted = server.ReceiveBatch(remote, std::span{bytes}.first(resent)).Value();
                    const auto decision = server.Consume(remote, 41).Value();
                    const auto size = server.EncodeAcknowledgement(remote, bytes).Value();
                    const auto ack = client.Acknowledge(local, std::span{bytes}.first(size)).Value();
                    valid = recorded == NetworkInputRecordStatus::Queued && sent == resent && admitted == 1 && !decision.missing &&
                            ack.AcceptedFor(local, 0) && client.Shutdown().HasValue() && !ack.AcceptedFor(local, 0);
                    retired = live.Snapshot();
                }
                released = live.Snapshot();
                total = probe.Snapshot();
            }
            REQUIRE(valid);
            REQUIRE_FALSE(released.incomplete);
            CHECK(setup.requests == 2);
            CHECK(total.requests == setup.requests);
            CHECK(retired.liveBytes > 0);
            if (!controlBytes)
                controlBytes = retired.liveBytes;
            CHECK(retired.liveBytes == *controlBytes);
            CHECK(setup.requestedBytes == window * sizeof(Input::GameplayInputFrame) + *controlBytes);
            CHECK(released.liveBytes == 0);
        }
    }

    TEST_CASE("Local visual repair and remote interpolation respect pause and scene boundaries", "[network][prediction][qualification]") {
        const auto grant = PlayerGrant(true);
        const LocalPresentationScope owner{grant.binding, {6}, grant.admission};
        auto local = LocalCorrectionPresentation::Create(owner, {4, 2.0F, 1.0F}).Value();
        // These are host-provided poses at the presentation boundary. No state restore or replay occurs here.
        const Math::Transform displayed{{9, 0, 0}};
        const Math::Transform corrected{{8, 0, 0}};
        REQUIRE(local.Correct(owner, {1, 100, displayed, corrected}) == LocalCorrectionResult::Blending);

        auto observer = grant.binding;
        observer.role = ReplicationExecutionRole::SimulatedClient;
        observer.localPeer = Id<NetworkPeerId>(8);
        const RemotePresentationScope scope{observer, owner.scene, TestSupport::Connection(), TestSupport::Session(), 1};
        auto clock = NetworkTickAlignment::Create(scope.connection, scope.session, {8, 8, 2}).Value();
        REQUIRE(clock.Observe({scope.connection, scope.session, scope.clockEpoch, 1, 100, 100, 4}).HasValue());
        auto remote = RemotePresentationBuffer::Create(scope, {3, 2, 5, 2}).Value();
        REQUIRE(remote.Observe(scope, {100, 1, {{4, 0, 0}, {}}}) == RemoteSampleAdmission::Accepted);
        REQUIRE(local.Present(owner, 100, 0, corrected) == displayed);
        REQUIRE(remote.Present(scope, clock.Snapshot()).pose.value().translation.x == 4.0F);
        for (std::uint64_t tick = 101; tick <= 104; ++tick) {
            const auto elapsed = static_cast<float>(tick - 100);
            const auto visual = local.Present(owner, tick, 0, corrected);
            CHECK(visual.translation.x - corrected.translation.x == 1.0F - elapsed * 0.25F);
            const auto mapping = clock.Advance(tick).Value();
            if (tick == 103)
                REQUIRE(remote.Observe(scope, {104, 2, {corrected.translation, corrected.rotation}}) == RemoteSampleAdmission::Accepted);
            const auto sample = remote.Present(scope, mapping);
            REQUIRE(sample.pose.has_value());
            if (tick < 103) {
                CHECK(sample.mode == RemotePresentationMode::Held);
                CHECK(sample.pose->translation.x == 4.0F);
            } else {
                CHECK(sample.mode == (tick == 103 ? RemotePresentationMode::Interpolated : RemotePresentationMode::Exact));
                CHECK(sample.pose->translation.x == 4.0F + elapsed);
            }
        }
        REQUIRE(corrected.translation.x == 8.0F);
        REQUIRE(clock.Pause().HasValue());
        REQUIRE_FALSE(remote.Present(scope, clock.Snapshot()).pose);
        REQUIRE(clock.Resume().HasValue());
        const auto epoch = clock.Snapshot().clockEpoch;
        REQUIRE(epoch != scope.clockEpoch);
        REQUIRE(clock.Observe({scope.connection, scope.session, epoch, 2, 104, 104, 4}).HasValue());
        REQUIRE_FALSE(remote.Present(scope, clock.Snapshot()).pose);
        REQUIRE(local.Correct(owner, {2, 105, displayed, corrected}) == LocalCorrectionResult::Blending);
        auto replaced = owner;
        ++replaced.scene.value;
        REQUIRE(local.Present(replaced, 106, 0, corrected) == corrected);
        REQUIRE(local.Present(owner, 106, 0, corrected) == corrected);
    }
}  // namespace Horo::Network
