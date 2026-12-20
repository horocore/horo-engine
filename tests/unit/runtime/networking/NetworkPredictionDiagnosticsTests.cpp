#include "AllocationProbe.h"
#include "Horo/Network/NetworkPredictionDiagnostics.h"
#include "NetworkTestUtils.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <thread>
#include <utility>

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
        REQUIRE(first.firstDivergence == first.divergence.records.front());
        REQUIRE(second.firstDivergence == first.firstDivergence);
        const auto &record = first.divergence.records.front();
        REQUIRE(record.comparison == Comparison(43));
        REQUIRE(record.object == InputGrant(true).binding.object);
        REQUIRE(record.schema == Id<ReplicationSchemaId>(15));
        REQUIRE(record.ownership == Id<ReplicationRoleRevision>(5));
        CHECK(record.recipient == Id<NetworkPeerId>(3));
        CHECK(record.recipient != InputGrant(true).remote);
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
        CHECK_FALSE(debugger.Snapshot().firstDivergence);
        REQUIRE(producer.Observe(grant, 0, receipt, mismatch));
        REQUIRE(debugger.Publish(Source, 2));
        auto direct = debugger.Snapshot().divergence.records.front();
        direct.latestMissingTick = 1;  // Predates sequence one in this stream.
        REQUIRE_FALSE(debugger.Observe(Source, direct));
    }

    TEST_CASE("Repeated input receipt comparisons cannot exhaust divergence or capture history", "[network][debugger][prediction]") {
        NetworkDebugger debugger;
        REQUIRE(debugger.Begin(Source, true));
        InputLink link;
        NetworkPredictionDiagnostics producer{debugger, link.local};
        link.Advance(41, true);
        link.Advance(42);
        const auto ack = link.Receipt();
        const auto original = Comparison(42);
        REQUIRE(producer.Observe(link.local, 0, ack, original));
        auto sibling = original;
        sibling.field = FieldId::Create(24).Value();
        REQUIRE(producer.Observe(link.local, 0, ack, sibling));
        REQUIRE(debugger.Publish(Source, 1));

        auto conflict = original;
        conflict.correctionMicrounits = 91;
        conflict.predicted = ComputeSha256(std::array{std::byte{9}});
        CHECK_FALSE(producer.Observe(link.local, 0, ack, conflict));
        std::size_t admitted{};
        for (std::size_t i = 0; i < 300; ++i)
            if (producer.Observe(link.local, 0, ack, original))
                ++admitted;
        CHECK(admitted == 0);
        REQUIRE(debugger.Publish(Source, 2));
        const auto saved = debugger.Snapshot();
        CHECK(saved.capture.size == 2);
        CHECK(saved.capture.dropped == 0);
        CHECK(saved.divergence.dropped == 0);
        REQUIRE(saved.divergence.size == 2);
        REQUIRE(saved.divergence.records[0].comparison == original);
        REQUIRE(saved.divergence.records[1].comparison == sibling);

        REQUIRE(debugger.Request(Source, saved.revision, NetworkCaptureAction::Clear));
        REQUIRE(debugger.Publish(Source, 3));
        REQUIRE(producer.Observe(link.local, 0, ack, original));
        REQUIRE(debugger.Publish(Source, 4));
        REQUIRE(debugger.Snapshot().capture.records.front().sequence == 3);
    }

    TEST_CASE("A prediction stream retains its autonomous recipient across eviction", "[network][debugger][prediction]") {
        NetworkDebugger debugger;
        REQUIRE(debugger.Begin(Source, true));
        const auto initial = Scenario(true).divergence.records.front();
        REQUIRE(debugger.Observe(Source, initial));
        auto other = initial;
        other.recipient = {};
        CHECK_FALSE(debugger.Observe(Source, other));
        other.comparison.field = FieldId::Create(24).Value();
        other.recipient = Id<NetworkPeerId>(13);
        CHECK_FALSE(debugger.Observe(Source, other));

        auto replacement = other;
        replacement.ownership = Id<ReplicationRoleRevision>(6);
        for (std::uint32_t field = 1; field <= 32; ++field) {
            replacement.comparison.field = FieldId::Create(field).Value();
            REQUIRE(debugger.Observe(Source, replacement));
        }
        auto conflicting = replacement;
        conflicting.comparison.field = FieldId::Create(33).Value();
        conflicting.recipient = initial.recipient;
        CHECK_FALSE(debugger.Observe(Source, conflicting));

        // Only the pinned first mismatch still identifies the original recipient.
        CHECK_FALSE(debugger.Observe(Source, other));
        REQUIRE(debugger.Observe(Source, initial));
        REQUIRE(debugger.Publish(Source, 1));
        const auto saved = debugger.Snapshot();
        CHECK(saved.firstDivergence == initial);
        CHECK(saved.divergence.dropped == 2);
        CHECK(saved.capture.size == 34);
    }

    TEST_CASE("Eviction cannot contradict the first visible divergence receipt", "[network][debugger][prediction]") {
        NetworkDebugger debugger;
        REQUIRE(debugger.Begin(Source, true));
        const auto initial = Scenario(true).divergence.records.front();
        REQUIRE(debugger.Observe(Source, initial));
        auto other = initial;
        ++other.inputStream;
        for (std::uint32_t field = 1; field <= 32; ++field) {
            other.comparison.field = FieldId::Create(field).Value();
            REQUIRE(debugger.Observe(Source, other));
        }

        auto conflict = initial;
        SECTION("same field with another canonical comparison") {
            std::swap(conflict.comparison.predicted, conflict.comparison.authoritative);
        }
        SECTION("another field with an overlapping retired interval") {
            conflict.comparison.field = FieldId::Create(24).Value();
            conflict.firstSequence = 2;
        }
        SECTION("a later tick cannot erase cumulative loss") {
            ++conflict.comparison.tick;
            conflict.firstSequence = ++conflict.lastSequence;
            conflict.latestMissingTick = 0;
        }
        SECTION("an earlier receipt cannot overlap a pinned interval") {
            --conflict.comparison.tick;
            --conflict.lastSequence;
        }
        CHECK_FALSE(debugger.Observe(Source, conflict));
        // Identical evidence may return after eviction. Only the rolling window suppresses duplicates.
        REQUIRE(debugger.Observe(Source, initial));
        CHECK_FALSE(debugger.Observe(Source, initial));
        REQUIRE(debugger.Publish(Source, 1));
        const auto saved = debugger.Snapshot();
        CHECK(saved.firstDivergence == initial);
        CHECK(saved.divergence.dropped == 2);
        CHECK(saved.capture.size == 34);
        REQUIRE(debugger.Request(Source, saved.revision, NetworkCaptureAction::Clear));
        REQUIRE(debugger.Publish(Source, 2));
        CHECK(debugger.Observe(Source, conflict));
    }

    TEST_CASE("A retained receipt has one retired interval and gap across all compared fields", "[network][debugger][prediction]") {
        NetworkDebugger debugger;
        REQUIRE(debugger.Begin(Source, true));
        InputLink link;
        NetworkPredictionDiagnostics producer{debugger, link.local};
        link.Advance(41, true);
        link.Advance(42);
        link.Advance(43);
        const auto ack = link.Receipt();
        REQUIRE(producer.Observe(link.local, 0, ack, Comparison(43)));
        REQUIRE(debugger.Publish(Source, 1));
        const auto original = debugger.Snapshot().divergence.records.front();

        // Each candidate is individually well formed but contradicts the same accepted receipt.
        auto prefix = original;
        prefix.comparison.field = FieldId::Create(24).Value();
        ++prefix.firstSequence;
        CHECK_FALSE(debugger.Observe(Source, prefix));
        auto suffix = original;
        suffix.comparison.category = NetworkPredictionCategory::Scene;
        ++suffix.lastSequence;
        CHECK_FALSE(debugger.Observe(Source, suffix));
        auto gap = original;
        gap.comparison.field = FieldId::Create(25).Value();
        gap.latestMissingTick = 0;
        CHECK_FALSE(debugger.Observe(Source, gap));

        REQUIRE(producer.Observe(link.local, 0, ack, prefix.comparison));
        REQUIRE(producer.Observe(link.local, 0, ack, suffix.comparison));
        REQUIRE(producer.Observe(link.local, 0, ack, gap.comparison));
        ++gap.inputStream;
        REQUIRE(debugger.Observe(Source, gap));
        REQUIRE(debugger.Publish(Source, 2));
        const auto saved = debugger.Snapshot();
        REQUIRE(saved.divergence.size == 5);
        REQUIRE(saved.divergence.records.front() == original);
        REQUIRE(saved.capture.size == 5);
        REQUIRE(saved.capture.records[4].sequence == 5);

        REQUIRE(debugger.Request(Source, saved.revision, NetworkCaptureAction::Clear));
        REQUIRE(debugger.Publish(Source, 3));
        REQUIRE(debugger.Observe(Source, prefix));
    }

    TEST_CASE("Retained divergence receipts agree across ticks regardless of observation order", "[network][debugger][prediction]") {
        NetworkDebugger debugger;
        REQUIRE(debugger.Begin(Source, true));
        const auto first = Scenario(true).divergence.records.front();  // Tick 43 retires [1,3], including a gap at 41.
        auto later = first;
        later.comparison = Comparison(46);
        later.firstSequence = 5;  // No mismatch was reported for sequence 4.
        later.lastSequence = 6;
        SECTION("later comparisons follow earlier evidence") {
            REQUIRE(debugger.Observe(Source, first));
            auto invalid = later;
            --invalid.comparison.tick;
            CHECK_FALSE(debugger.Observe(Source, invalid));
            invalid = later;
            invalid.firstSequence = first.lastSequence;
            CHECK_FALSE(debugger.Observe(Source, invalid));
            invalid = later;
            invalid.latestMissingTick = 0;
            CHECK_FALSE(debugger.Observe(Source, invalid));
            invalid.latestMissingTick = first.comparison.tick;
            CHECK_FALSE(debugger.Observe(Source, invalid));
            REQUIRE(debugger.Observe(Source, later));
        }
        SECTION("a delayed comparison precedes the retained tick") {
            REQUIRE(debugger.Observe(Source, later));
            auto invalid = first;
            invalid.latestMissingTick = 42;
            CHECK_FALSE(debugger.Observe(Source, invalid));
            REQUIRE(debugger.Observe(Source, first));
        }
        auto next = later;
        next.comparison = Comparison(47);
        next.firstSequence = 7;
        next.lastSequence = 7;
        next.latestMissingTick = 47;
        REQUIRE(debugger.Observe(Source, next));
        auto independent = first;
        ++independent.inputStream;
        independent.comparison = Comparison(47);
        independent.latestMissingTick = 0;
        REQUIRE(debugger.Observe(Source, independent));
        REQUIRE(debugger.Publish(Source, 1));
        const auto saved = debugger.Snapshot();
        CHECK(saved.divergence.size == 4);
        CHECK(saved.divergence.dropped == 0);
        REQUIRE(saved.capture.size == 4);
        CHECK(saved.capture.records[3].sequence == 4);
    }

    TEST_CASE("Direct divergence observations cannot retire more than one input window", "[network][debugger][prediction]") {
        NetworkDebugger debugger;
        REQUIRE(debugger.Begin(Source, true));
        auto record = Scenario(true).divergence.records.front();
        record.firstSequence = 1;
        record.lastSequence = MaximumNetworkInputWindow + 1;
        record.comparison.tick = 40 + record.lastSequence;
        CHECK_FALSE(debugger.Observe(Source, record));

        // The lifetime sequence can exceed the window. Only the newly retired inclusive range is bounded.
        record.firstSequence = 2;
        REQUIRE(debugger.Observe(Source, record));
        ++record.inputStream;
        record.comparison.tick = std::numeric_limits<std::uint64_t>::max();
        record.lastSequence = record.comparison.tick;
        record.firstSequence = record.lastSequence - MaximumNetworkInputWindow;
        CHECK_FALSE(debugger.Observe(Source, record));
        ++record.firstSequence;
        REQUIRE(debugger.Observe(Source, record));
        REQUIRE(debugger.Publish(Source, 1));
        const auto snapshot = debugger.Snapshot();
        REQUIRE(snapshot.divergence.size == 2);
        REQUIRE(snapshot.capture.size == 2);
        REQUIRE(snapshot.divergence.records[0].firstSequence == 2);
        REQUIRE(snapshot.divergence.records[1] == record);
    }

    TEST_CASE("Divergence identity is scoped to the retained field occurrence", "[network][debugger][prediction]") {
        const auto original = Scenario(true).divergence.records.front();
        NetworkDebugger debugger;
        REQUIRE(debugger.Begin(Source, true));
        REQUIRE(debugger.Observe(Source, original));
        auto altered = original;
        altered.firstSequence = 2;
        altered.latestMissingTick = 42;
        REQUIRE_FALSE(debugger.Observe(Source, altered));

        std::array<NetworkPredictionDivergence, 8> variants;
        variants.fill(original);
        variants[0].session = Id<NetworkSessionGeneration>(8);
        variants[1].object = original.object.NextGeneration().Value();
        variants[2].ownership = Id<ReplicationRoleRevision>(6);
        variants[3].schema = Id<ReplicationSchemaId>(16);
        variants[4].schemaVersion.minor = 1;
        ++variants[5].inputStream;
        variants[6].comparison.category = NetworkPredictionCategory::Scene;
        ++variants[7].comparison.tick;
        ++variants[7].lastSequence;
        variants[7].firstSequence = variants[7].lastSequence;
        for (const auto &variant : variants)
            REQUIRE(debugger.Observe(Source, variant));

        auto other = original;
        // Fill the remaining slots with distinct fields. The oldest record still suppresses duplicates until evicted.
        for (std::uint32_t field = 1; field <= 32 - 1 - variants.size(); ++field) {
            other.comparison.field = FieldId::Create(original.comparison.field.Value() + field).Value();
            REQUIRE(debugger.Observe(Source, other));
        }
        REQUIRE_FALSE(debugger.Observe(Source, original));
        other.comparison.field = FieldId::Create(1).Value();
        REQUIRE(debugger.Observe(Source, other));
        REQUIRE(debugger.Observe(Source, original));
        REQUIRE(debugger.Publish(Source, 1));
        const auto saved = debugger.Snapshot();
        REQUIRE(saved.divergence.dropped == 2);
        REQUIRE(saved.divergence.records.back() == original);
        REQUIRE(saved.capture.size == 34);
    }

    TEST_CASE("The first observed mismatch belongs to its source and clear interval across authority changes",
              "[network][debugger][prediction]") {
        NetworkDebugger debugger;
        REQUIRE(debugger.Begin(Source, true));
        REQUIRE(debugger.Request(Source, debugger.Snapshot().revision, NetworkCaptureAction::Pause));
        REQUIRE(debugger.Publish(Source, 1));
        const auto initial = Scenario(true).divergence.records.front();
        auto replacement = initial;
        replacement.object = NetworkObjectId::Create(Id<ReplicationAuthorityEpoch>(12), 9, 2).Value();
        replacement.ownership = Id<ReplicationRoleRevision>(6);
        ++replacement.inputStream;
        replacement.comparison = Comparison(3);
        replacement.latestMissingTick = 0;
        REQUIRE(debugger.Observe(Source, initial));
        REQUIRE(debugger.Observe(Source, replacement));
        CHECK_FALSE(debugger.Snapshot().firstDivergence);
        REQUIRE(debugger.Publish(Source, 2));
        const auto saved = debugger.Snapshot();
        CHECK(saved.capture.size == 0);
        CHECK(saved.firstDivergence == initial);
        REQUIRE(debugger.Request(Source, saved.revision, NetworkCaptureAction::Clear));
        REQUIRE(debugger.Publish(Source, 3));
        CHECK_FALSE(debugger.Snapshot().firstDivergence);
        REQUIRE(debugger.Observe(Source, replacement));
        debugger.Detach();
        CHECK(debugger.Snapshot().firstDivergence == replacement);
        constexpr NetworkDiagnosticSource next{2, 4, 6, 9};
        REQUIRE(debugger.Begin(next, true));
        CHECK_FALSE(debugger.Snapshot().firstDivergence);
        CHECK(saved.firstDivergence == initial);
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
        REQUIRE(saved.firstDivergence);
        auto first = Comparison(41);
        first.correctionMicrounits = 5;
        CHECK(saved.firstDivergence->comparison == first);
        CHECK(saved.firstDivergence->firstSequence == 1);
        CHECK(saved.firstDivergence->lastSequence == 1);
        CHECK(saved.firstDivergence->recipient == Id<NetworkPeerId>(3));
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
        CHECK_FALSE(debugger.Snapshot().firstDivergence);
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
