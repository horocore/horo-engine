#include "Horo/Network/NetworkDiagnosticCapture.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Network {
    namespace {
        using Status = NetworkDiagnosticCaptureStatus;
        constexpr NetworkDiagnosticSource Source{4, 3, 2, 1};
        constexpr std::uint64_t Published = 100;
        using Buffer = std::array<std::byte, MaximumNetworkDiagnosticCaptureBytes>;

        /** @brief Simulate an explicit host grant for the displayed immutable snapshot. */
        NetworkDiagnosticCaptureConsent Approve(const NetworkDebuggerSnapshot &snapshot) {
            return {snapshot.source,
                    snapshot.provider,
                    snapshot.revision,
                    snapshot.lastClearRevision,
                    snapshot.publishedNanoseconds,
                    10,
                    256,
                    snapshot.capturePaused,
                    true};
        }

        /** @brief Use real owner-thread recording, including overflow and collector lifecycle commands. */
        struct CaptureFixture {
            NetworkDebugger debugger;
            NetworkConnectionRecord packet{ConnectionHandle::Create(13, 9).Value(), NetworkTransportEventKind::PacketReceived, 513};

            void Record(std::size_t count = 1) {
                REQUIRE(debugger.Begin(Source, true, NetworkDiagnosticProvider::Deterministic));
                for (std::size_t i = 0; i < count; ++i)
                    REQUIRE(debugger.Observe(Source, packet));
                REQUIRE(debugger.Publish(Source, Published));
            }

            void Reject(const NetworkDebuggerSnapshot &snapshot, const NetworkDiagnosticCaptureConsent &consent, Status expected,
                        std::uint64_t now = Published, std::size_t capacity = MaximumNetworkDiagnosticCaptureBytes) {
                Buffer output;
                output.fill(std::byte{0xaf});
                const auto before = output;
                const auto result = EncodeNetworkDiagnosticCapture(snapshot, consent, now, std::span{output}.first(capacity));
                CHECK(result.status == expected);
                CHECK(result.bytes == 0);
                CHECK(result.dropped == 0);
                CHECK(output == before);
            }
        };
    }  // namespace

    TEST_CASE_METHOD(CaptureFixture, "Diagnostic capture v1 exports only allowlisted metadata", "[network][diagnostic_capture]") {
        Record();
        auto snapshot = debugger.Snapshot();
        const auto consent = Approve(snapshot);
        Buffer output{};
        const auto result = EncodeNetworkDiagnosticCapture(snapshot, consent, Published + 10, output);
        REQUIRE(result.status == Status::Complete);
        constexpr std::array<unsigned char, 37> expected{'H', 'N', 'D', 'C', 1, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0,
                                                         0,   0,   0,   0,   0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 2, 1};
        REQUIRE(result.bytes == expected.size());
        CHECK(std::ranges::equal(std::span{output}.first(result.bytes), std::as_bytes(std::span{expected})));
        snapshot.capture.records[0].connection = ConnectionHandle::Create(99, 7).Value();
        snapshot.connections.records[0].peerSessionGeneration = 456;
        snapshot.rpcEvents.size = 1;
        snapshot.rpcEvents.records[0].invocation = 123;
        snapshot.capture.records[1].amount = 999;
        Buffer changed{};
        REQUIRE(EncodeNetworkDiagnosticCapture(snapshot, consent, Published, changed).status == Status::Complete);
        CHECK(changed == output);
        Reject(snapshot, consent, Status::InsufficientSpace, Published, expected.size() - 1);
    }

    TEST_CASE_METHOD(CaptureFixture, "Diagnostic capture preserves approved counter kinds and order", "[network][diagnostic_capture]") {
        Record();
        REQUIRE(debugger.Observe(Source, NetworkReplicationRecord{.published = 12}));
        REQUIRE(debugger.Observe(Source, NetworkRpcRecord{.accepted = 13}));
        REQUIRE(debugger.Observe(Source, NetworkPredictionRecord{.localTick = 14}));
        REQUIRE(debugger.Observe(Source, NetworkInterestRecord{.considered = 21, .relevant = 15}));
        REQUIRE(debugger.Publish(Source, Published));
        const auto snapshot = debugger.Snapshot();
        Buffer output{};
        const auto result = EncodeNetworkDiagnosticCapture(snapshot, Approve(snapshot), Published, output);
        REQUIRE(result.status == Status::Complete);
        REQUIRE(result.bytes == 20 + 5 * 17);
        for (std::size_t i = 1; i < 5; ++i) {
            CHECK(output[20 + i * 17 + 7] == static_cast<std::byte>(i + 1));
            CHECK(output[20 + i * 17 + 8] == static_cast<std::byte>(i + 1));
            CHECK(output[20 + i * 17 + 16] == static_cast<std::byte>(i + 11));
        }
    }

    TEST_CASE_METHOD(CaptureFixture, "Diagnostic capture reports upstream and export overflow without wrapping",
                     "[network][diagnostic_capture]") {
        Record(260);
        auto snapshot = debugger.Snapshot();
        auto consent = Approve(snapshot);
        Buffer output{};
        auto result = EncodeNetworkDiagnosticCapture(snapshot, consent, Published, output);
        REQUIRE(result.status == Status::Complete);
        CHECK(result.bytes == output.size());
        CHECK(result.dropped == 4);
        consent.maximumRecords = 2;
        output.fill(std::byte{0xaf});
        result = EncodeNetworkDiagnosticCapture(snapshot, consent, Published, output);
        REQUIRE(result.status == Status::Complete);
        REQUIRE(result.bytes == 54);
        CHECK(result.dropped == 258);
        CHECK(output[18] == std::byte{1});
        CHECK(output[19] == std::byte{2});
        CHECK(output[44] == std::byte{2});
        CHECK(output[result.bytes] == std::byte{0xaf});
        snapshot.capture.dropped = std::numeric_limits<std::uint64_t>::max();
        result = EncodeNetworkDiagnosticCapture(snapshot, consent, Published, output);
        CHECK(result.dropped == snapshot.capture.dropped);
        CHECK(output[19] == std::byte{0xff});
    }

    TEST_CASE_METHOD(CaptureFixture, "Diagnostic capture pins explicit consent through pause, clear and replacement",
                     "[network][diagnostic_capture]") {
        Record();
        auto snapshot = debugger.Snapshot();
        const auto first = Approve(snapshot);
        Reject(snapshot, {}, Status::Denied);
        auto wrongSource = first;
        ++wrongSource.source.sceneGeneration;
        Reject(snapshot, wrongSource, Status::Stale);
        auto withdrawn = first;
        withdrawn.approved = false;
        Reject(snapshot, withdrawn, Status::Denied);
        Reject(snapshot, first, Status::Stale, Published - 1);
        Reject(snapshot, first, Status::Stale, Published + 11);
        REQUIRE(debugger.Request(Source, snapshot.revision, NetworkCaptureAction::Pause));
        REQUIRE(debugger.Publish(Source, Published));
        snapshot = debugger.Snapshot();
        Reject(snapshot, first, Status::Stale);
        auto paused = Approve(snapshot);
        Buffer output{};
        REQUIRE(EncodeNetworkDiagnosticCapture(snapshot, paused, Published, output).status == Status::Complete);
        CHECK(output[6] == std::byte{1});
        paused.capturePaused = false;
        Reject(snapshot, paused, Status::Stale);
        REQUIRE(debugger.Observe(Source, packet));
        REQUIRE(debugger.Request(Source, snapshot.revision, NetworkCaptureAction::Clear));
        REQUIRE(debugger.Request(Source, snapshot.revision, NetworkCaptureAction::Resume));
        REQUIRE(debugger.Publish(Source, Published));
        snapshot = debugger.Snapshot();
        REQUIRE(snapshot.capture.size == 0);
        Reject(snapshot, first, Status::Stale);
        auto cleared = Approve(snapshot);
        cleared.lastClearRevision = 0;
        Reject(snapshot, cleared, Status::Stale);
        REQUIRE(debugger.Observe(Source, packet));
        REQUIRE(debugger.Publish(Source, Published));
        snapshot = debugger.Snapshot();
        REQUIRE(EncodeNetworkDiagnosticCapture(snapshot, Approve(snapshot), Published, output).status == Status::Complete);
        CHECK(output[27] == std::byte{2});
        const auto prior = Approve(snapshot);
        REQUIRE(debugger.Begin({4, 4, 2, 1}, true));
        REQUIRE(debugger.Publish(debugger.Source(), Published));
        Reject(debugger.Snapshot(), prior, Status::Stale);
        debugger.Detach();
        snapshot = debugger.Snapshot();
        Reject(snapshot, Approve(snapshot), Status::Denied);
        REQUIRE(debugger.Begin({4, 5, 2, 1}, false));
        REQUIRE(debugger.Publish(debugger.Source(), Published));
        snapshot = debugger.Snapshot();
        Reject(snapshot, Approve(snapshot), Status::Denied);
    }

    TEST_CASE_METHOD(CaptureFixture, "Malformed diagnostic metadata cannot yield a partial export", "[network][diagnostic_capture]") {
        Record(2);
        auto snapshot = debugger.Snapshot();
        auto consent = Approve(snapshot);
        consent.maximumRecords = 1;
        SECTION("history exceeds its fixed storage") {
            snapshot.capture.size = 257;
        }
        SECTION("unknown kind outside the requested prefix") {
            snapshot.capture.records[1].kind = NetworkCaptureKind::Count;
        }
        SECTION("sequence repeats") {
            snapshot.capture.records[1].sequence = 1;
        }
        SECTION("missing transport identity") {
            snapshot.capture.records[0].connection = {};
        }
        SECTION("unavailable provider") {
            snapshot.provider = consent.provider = NetworkDiagnosticProvider::Unavailable;
        }
        SECTION("empty approval window") {
            consent.maximumAgeNanoseconds = 0;
        }
        SECTION("oversized record grant") {
            consent.maximumRecords = 257;
        }
        SECTION("clear revision in the future") {
            snapshot.lastClearRevision = consent.lastClearRevision = snapshot.revision + 1;
        }
        Reject(snapshot, consent, Status::Invalid);
    }
}  // namespace Horo::Network
