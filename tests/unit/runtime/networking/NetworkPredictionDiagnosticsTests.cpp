#include "AllocationProbe.h"
#include "Horo/Network/NetworkPredictionDiagnostics.h"
#include "NetworkTestUtils.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <thread>

namespace Horo::Network {
    namespace {
        using TestSupport::Id;
        constexpr NetworkDiagnosticSource Source{2, 4, 6, 8};

        /** @brief One host grant with different local admission handles on the two endpoints. */
        NetworkInputGrant InputGrant(const bool client) {
            const auto player = Id<NetworkPeerId>(3);
            ReplicationRoleBinding binding{Id<ReplicationRoleRevision>(5),
                                           Id<NetworkSessionGeneration>(7),
                                           NetworkObjectId::Create(Id<ReplicationAuthorityEpoch>(11), 9, 2).Value(),
                                           Id<ReplicationSchemaId>(15),
                                           {1, 0},
                                           client ? ReplicationExecutionRole::AutonomousClient : ReplicationExecutionRole::AuthorityServer,
                                           client ? std::optional{player} : std::nullopt,
                                           player};
            return {binding,
                    TestSupport::Connection(client ? 1 : 7),
                    TestSupport::Session(client ? 6 : 8),
                    client ? Id<NetworkPeerId>(13) : player,
                    Id<NetworkInputStreamId>(17),
                    TestSupport::WireIdentity<MessageSchemaId>(19),
                    41};
        }

        /** @brief A semantic owner supplies canonical digests, including a sub-unit mismatch. */
        NetworkPredictionComparison Comparison(std::uint64_t tick) {
            constexpr std::array predicted{std::byte{1}, std::byte{2}};
            constexpr std::array authoritative{std::byte{1}, std::byte{3}};
            return {tick,
                    FieldId::Create(23).Value(),
                    NetworkPredictionCategory::Gameplay,
                    ComputeSha256(predicted),
                    ComputeSha256(authoritative),
                    0};
        }

        /** @brief Real paired ledgers with independent delivery and cumulative acknowledgement. */
        struct InputLink final {
            NetworkInputGrant local = InputGrant(true);
            NetworkInputGrant remote = InputGrant(false);
            NetworkInputHistory client = NetworkInputHistory::Create(local, {3, 2}).Value();
            NetworkInputHistory server = NetworkInputHistory::Create(remote, {3, 2}).Value();
            std::array<std::byte, MaximumNetworkInputPacketBytes> bytes{};

            void Advance(Input::SimulationTick tick, bool missing = false) {
                REQUIRE(client.Record(local, {tick}).Value() == NetworkInputRecordStatus::Queued);
                if (!missing) {
                    const auto size = client.EncodeBatch(local, tick, bytes).Value();
                    REQUIRE(server.ReceiveBatch(remote, std::span{bytes}.first(size)).Value() == 1);
                }
                REQUIRE(server.Consume(remote, tick).Value().missing == missing);
            }

            NetworkInputAcknowledgement Receipt() {
                const auto size = server.EncodeAcknowledgement(remote, bytes).Value();
                return client.Acknowledge(local, std::span{bytes}.first(size)).Value();
            }
        };

        /** @brief Drives real cumulative acknowledgement after command loss and two delayed receipts. */
        NetworkDebuggerSnapshot Scenario(bool enabled) {
            NetworkDebugger debugger;
            REQUIRE(debugger.Begin(Source, enabled));
            const auto local = InputGrant(true);
            const auto remote = InputGrant(false);
            NetworkPredictionDiagnostics diagnostics{debugger, local};
            auto client = NetworkInputHistory::Create(local, {3, 2}).Value();
            auto server = NetworkInputHistory::Create(remote, {3, 2}).Value();
            std::array<std::byte, MaximumNetworkInputPacketBytes> bytes;
            for (std::uint64_t tick = 41; tick <= 43; ++tick)
                REQUIRE(client.Record(local, {tick, 0.25F}).Value() == NetworkInputRecordStatus::Queued);
            const auto count = client.EncodeBatch(local, 42, bytes).Value();
            REQUIRE(server.ReceiveBatch(remote, std::span{bytes}.first(count)).Value() == 2);
            REQUIRE(server.Consume(remote, 41).Value().missing);
            REQUIRE_FALSE(server.Consume(remote, 42).Value().missing);
            REQUIRE_FALSE(server.Consume(remote, 43).Value().missing);
            const auto receipt = server.EncodeAcknowledgement(remote, bytes).Value();
            const auto ack = client.Acknowledge(local, std::span{bytes}.first(receipt)).Value();
            REQUIRE(ack.correctionRequired);
            REQUIRE(diagnostics.Observe(local, 0, ack, Comparison(43)) == enabled);
            REQUIRE(debugger.Snapshot().divergence.size == 0);
            REQUIRE(debugger.Publish(Source, 1));
            const auto saved = debugger.Snapshot();
            for (std::uint64_t tick = 44; tick <= 46; ++tick)
                REQUIRE(client.Record(local, {tick}).Value() == NetworkInputRecordStatus::Queued);
            REQUIRE(client.Record(local, {47}).Value() == NetworkInputRecordStatus::ResyncRequired);
            REQUIRE(server.Shutdown().HasValue());
            debugger.Detach();
            return saved;
        }
    }  // namespace

    TEST_CASE("Prediction divergence is deterministic across loss, delayed ACK, overflow and detach", "[network][debugger][prediction]") {
        const auto first = Scenario(true);
        const auto second = Scenario(true);
        REQUIRE(Scenario(false).divergence.size == 0);
        REQUIRE(first.divergence.size == 1);
        REQUIRE(second.divergence.records == first.divergence.records);
        const auto &record = first.divergence.records.front();
        REQUIRE(record.comparison == Comparison(43));
        REQUIRE(record.object == InputGrant(true).binding.object);
        REQUIRE(record.schema == Id<ReplicationSchemaId>(15));
        REQUIRE(record.ownership == Id<ReplicationRoleRevision>(5));
        REQUIRE(record.firstSequence == 1);
        REQUIRE(record.lastSequence == 3);
        REQUIRE(record.latestMissingTick == 41);
        REQUIRE(first.prediction.size == 0);
        REQUIRE(first.capture.size == 1);
        REQUIRE(first.capture.records.front().kind == NetworkCaptureKind::Prediction);
        REQUIRE(first.capture.records.front().amount == 43);
    }

    TEST_CASE("Prediction observations require the exact accepting grant and retired prefix", "[network][debugger][prediction]") {
        NetworkDebugger debugger;
        REQUIRE(debugger.Begin(Source, true));
        InputLink link;
        link.Advance(41);
        link.Advance(42);
        link.Advance(43);
        const auto ack = link.Receipt();
        const auto grant = link.local;
        NetworkPredictionDiagnostics producer{debugger, grant};
        auto other = grant;
        other.stream = Id<NetworkInputStreamId>(18);
        NetworkPredictionDiagnostics replaced{debugger, other};
        CHECK_FALSE(replaced.Observe(other, 0, ack, Comparison(43)));
        other = grant;
        other.admission = TestSupport::Session(9);
        NetworkPredictionDiagnostics reconnected{debugger, other};
        CHECK_FALSE(reconnected.Observe(other, 0, ack, Comparison(43)));
        CHECK_FALSE(producer.Observe(grant, 2, ack, Comparison(43)));
        REQUIRE(producer.Observe(grant, 0, ack, Comparison(43)));
        link.Advance(44);
        const auto next = link.Receipt();
        CHECK_FALSE(producer.Observe(grant, 0, next, Comparison(44)));
        REQUIRE(producer.Observe(grant, 3, next, Comparison(44)));
        REQUIRE(debugger.Publish(Source, 1));
        const auto saved = debugger.Snapshot();
        REQUIRE(saved.divergence.size == 2);
        REQUIRE(saved.divergence.records[0].firstSequence == 1);
        REQUIRE(saved.divergence.records[1].firstSequence == 4);
    }

    TEST_CASE("Prediction diagnostics reject stale grants and contradictory canonical or receipt evidence",
              "[network][debugger][prediction]") {
        NetworkDebugger debugger;
        REQUIRE(debugger.Begin(Source, true));
        const auto grant = InputGrant(true);
        NetworkPredictionDiagnostics producer{debugger, grant};
        InputLink link;
        link.Advance(41, true);
        link.Advance(42);
        link.Advance(43);
        const auto receipt = link.Receipt();
        const auto mismatch = Comparison(43);
        auto current = grant;
        current.binding.revision = Id<ReplicationRoleRevision>(8);
        REQUIRE_FALSE(producer.Observe(current, 0, receipt, mismatch));
        current = grant;
        current.stream = Id<NetworkInputStreamId>(8);
        REQUIRE_FALSE(producer.Observe(current, 0, receipt, mismatch));
        current = grant;
        current.admission = TestSupport::Session(9);
        REQUIRE_FALSE(producer.Observe(current, 0, receipt, mismatch));
        REQUIRE_FALSE(producer.Observe(grant, 3, receipt, mismatch));
        REQUIRE_FALSE(producer.Observe(grant, 1, receipt, mismatch));
        REQUIRE_FALSE(producer.Observe(grant, 0, {43, 3, 41, true}, mismatch));
        auto edited = receipt;
        edited.sequence = 2;
        REQUIRE_FALSE(producer.Observe(grant, 0, edited, mismatch));
        REQUIRE_FALSE(producer.Observe(grant, 0, {43, 3, 39, false}, mismatch));
        REQUIRE_FALSE(producer.Observe(grant, 0, {43, 3, 44, true}, mismatch));
        REQUIRE_FALSE(producer.Observe(grant, 0, receipt, Comparison(42)));
        auto invalid = mismatch;
        invalid.category = NetworkPredictionCategory::Count;
        REQUIRE_FALSE(producer.Observe(grant, 0, receipt, invalid));
        invalid = mismatch;
        invalid.field = {};
        REQUIRE_FALSE(producer.Observe(grant, 0, receipt, invalid));
        invalid = mismatch;
        invalid.predicted = {};
        REQUIRE_FALSE(producer.Observe(grant, 0, receipt, invalid));
        invalid.predicted = invalid.authoritative;
        invalid.correctionMicrounits = 123;
        REQUIRE_FALSE(producer.Observe(grant, 0, receipt, invalid));
        bool accepted = true;
        std::thread worker([&] {
            accepted = producer.Observe(grant, 0, receipt, mismatch);
        });
        worker.join();
        REQUIRE_FALSE(accepted);
        REQUIRE(debugger.Publish(Source, 1));
        REQUIRE(debugger.Snapshot().divergence.size == 0);
        REQUIRE(producer.Observe(grant, 0, receipt, mismatch));
        REQUIRE(debugger.Publish(Source, 2));
        auto direct = debugger.Snapshot().divergence.records.front();
        direct.latestMissingTick = 1;  // Predates sequence one in this stream.
        REQUIRE_FALSE(debugger.Observe(Source, direct));
    }

    TEST_CASE("Prediction diagnostics bound allocation and preserve the original capture on overflow", "[network][debugger][prediction]") {
        NetworkDebugger debugger;
        REQUIRE(debugger.Begin(Source, true));
        const auto grant = InputGrant(true);
        NetworkPredictionDiagnostics producer{debugger, grant};
        InputLink link;
        std::array<NetworkInputAcknowledgement, 302> receipts{};
        for (std::size_t index = 0; index < receipts.size(); ++index) {
            link.Advance(41 + index);
            receipts[index] = link.Receipt();
        }
        auto evidence = Comparison(41);
        bool accepted = true;
        Horo::Tests::AllocationProbe::Measurement allocation;
        {
            Horo::Tests::AllocationProbe::ScopedMeasurement measured;
            for (std::uint64_t sequence = 1; sequence <= 300; ++sequence) {
                evidence.tick = 40 + sequence;
                evidence.correctionMicrounits = sequence * 5;
                accepted = producer.Observe(grant, sequence - 1, receipts[sequence - 1], evidence) && accepted;
            }
            accepted = debugger.Publish(Source, 1) && accepted;
            allocation = measured.Snapshot();
        }
        REQUIRE(accepted);
        REQUIRE(allocation.requests == 0);
        const auto saved = debugger.Snapshot();
        REQUIRE(saved.divergence.size == 32);
        REQUIRE(saved.divergence.dropped == 268);
        REQUIRE(saved.divergence.records.front().comparison.tick == 309);
        REQUIRE(saved.divergence.records.back().comparison.correctionMicrounits == 1500);
        REQUIRE(saved.capture.records.front().amount == 41);
        REQUIRE(saved.capture.dropped == 44);
        REQUIRE(debugger.Request(Source, saved.revision, NetworkCaptureAction::Pause));
        REQUIRE(debugger.Publish(Source, 2));
        REQUIRE(producer.Observe(grant, 300, receipts[300], Comparison(341)));
        REQUIRE(debugger.Publish(Source, 3));
        REQUIRE(debugger.Snapshot().capture.dropped == 44);
        REQUIRE(debugger.Snapshot().divergence.dropped == 269);
        REQUIRE(debugger.Request(Source, debugger.Snapshot().revision, NetworkCaptureAction::Clear));
        REQUIRE(debugger.Publish(Source, 4));
        REQUIRE(debugger.Snapshot().divergence.size == 0);
        REQUIRE(debugger.Snapshot().divergence.dropped == 0);
        REQUIRE(saved.divergence.size == 32);
        debugger.Detach();
        REQUIRE_FALSE(producer.Observe(grant, 301, receipts[301], Comparison(342)));
        constexpr NetworkDiagnosticSource next{2, 4, 6, 9};
        REQUIRE(debugger.Begin(next, true));
        REQUIRE_FALSE(producer.Observe(grant, 301, receipts[301], Comparison(342)));
        REQUIRE(debugger.Publish(next, 5));
        REQUIRE(debugger.Snapshot().divergence.size == 0);
    }
}  // namespace Horo::Network
