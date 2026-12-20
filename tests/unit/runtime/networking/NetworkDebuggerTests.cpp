#include "AllocationProbe.h"
#include "Horo/Application/NetworkDebugger.h"
#include "Horo/Network/DeterministicTransport.h"
#include "Horo/Network/NetworkTickAlignment.h"
#include "Horo/Network/PeerSessionLifecycle.h"
#include "NetworkDebuggerLoopback.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <thread>
using namespace Horo;
using namespace Horo::Network;

namespace {
    constexpr NetworkDiagnosticSource Source{1, 2, 3, 4};

    ConnectionHandle MakeConnectionHandle() {
        return ConnectionHandle::Create(0, 1).Value();
    }
}  // namespace

TEST_CASE("Network diagnostics retain bounded evidence and immutable revisions without allocation", "[network][debugger]") {
    NetworkDebugger debugger;
    REQUIRE(debugger.Begin(Source, true));
    const auto first = debugger.Snapshot();
    const auto connection = MakeConnectionHandle();
    bool accepted = true;
    Horo::Tests::AllocationProbe::Measurement allocation;
    {
        Horo::Tests::AllocationProbe::ScopedMeasurement measured;
        for (int i = 0; i < 10000; ++i)
            accepted =
                debugger.Observe(Source, NetworkConnectionRecord{connection, NetworkTransportEventKind::PacketReceived, 7}) && accepted;
        accepted = debugger.Publish(Source, 100) && accepted;
        allocation = measured.Snapshot();
    }
    REQUIRE(accepted);
    REQUIRE(allocation.requests == 0);
    const auto snapshot = debugger.Snapshot();
    REQUIRE(snapshot.connections.size == 32);
    REQUIRE(snapshot.connections.dropped == 9968);
    REQUIRE(snapshot.capture.size == 256);
    REQUIRE(snapshot.capture.dropped == 9744);
    REQUIRE(snapshot.capture.records[255].sequence == 256);
    REQUIRE(first.capture.size == 0);
    REQUIRE(snapshot.revision > first.revision);
    REQUIRE(snapshot.source == Source);
}

TEST_CASE("Network diagnostics fence source replacement and bounded capture commands", "[network][debugger][lifecycle]") {
    NetworkDebugger debugger;
    REQUIRE(debugger.Begin(Source, true));
    REQUIRE(debugger.Publish(Source, 100));
    auto snapshot = debugger.Snapshot();
    REQUIRE_FALSE(debugger.Request({1, 2, 3, 5}, snapshot.revision, NetworkCaptureAction::Clear));
    REQUIRE_FALSE(debugger.Request(Source, snapshot.revision - 1, NetworkCaptureAction::Clear));
    REQUIRE(debugger.Request(Source, snapshot.revision, NetworkCaptureAction::Pause));
    REQUIRE_FALSE(debugger.Snapshot().capturePaused);
    REQUIRE(debugger.Publish(Source, 101));
    REQUIRE(debugger.Snapshot().capturePaused);
    REQUIRE(debugger.Observe(Source, NetworkConnectionRecord{MakeConnectionHandle(), NetworkTransportEventKind::Connected}));
    REQUIRE(debugger.Publish(Source, 102));
    REQUIRE(debugger.Snapshot().capture.size == 0);
    snapshot = debugger.Snapshot();
    for (int i = 0; i < 8; ++i)
        REQUIRE(debugger.Request(Source, snapshot.revision, NetworkCaptureAction::Resume));
    REQUIRE_FALSE(debugger.Request(Source, snapshot.revision, NetworkCaptureAction::Clear));
    REQUIRE(debugger.Publish(Source, 103));
    REQUIRE(debugger.Observe(Source, NetworkConnectionRecord{MakeConnectionHandle(), NetworkTransportEventKind::Connected}));
    REQUIRE(debugger.Publish(Source, 104));
    snapshot = debugger.Snapshot();
    REQUIRE(snapshot.capture.size == 1);
    REQUIRE(debugger.Request(Source, snapshot.revision, NetworkCaptureAction::Clear));
    debugger.Detach();
    REQUIRE_FALSE(debugger.Observe(Source, NetworkConnectionRecord{MakeConnectionHandle(), NetworkTransportEventKind::Connected}));
    REQUIRE_FALSE(debugger.Request(Source, snapshot.revision, NetworkCaptureAction::Resume));
    REQUIRE(debugger.Begin({1, 3, 3, 4}, true));
    REQUIRE_FALSE(debugger.Publish(Source, 105));
    REQUIRE_FALSE(debugger.Begin(Source, true));
    REQUIRE_FALSE(debugger.Observe(Source, NetworkConnectionRecord{MakeConnectionHandle(), NetworkTransportEventKind::Connected}));
    REQUIRE(debugger.Publish({1, 3, 3, 4}, 106));
    REQUIRE(debugger.Snapshot().capture.size == 0);
    REQUIRE(debugger.Snapshot().revision > snapshot.revision);
}

TEST_CASE("Disabled detached stale and wrong-thread network evidence cannot become live", "[network][debugger][lifecycle]") {
    using Application::NetworkDebuggerService;
    using Application::NetworkDebuggerState;
    NetworkDebugger debugger;
    REQUIRE_FALSE(debugger.Begin({}, true));
    REQUIRE(debugger.Begin(Source, false));
    REQUIRE_FALSE(debugger.Observe(Source, NetworkConnectionRecord{MakeConnectionHandle(), NetworkTransportEventKind::Connected}));
    REQUIRE(debugger.Publish(Source, 100));
    auto disabled = debugger.Snapshot();
    REQUIRE(NetworkDebuggerService::Assess(disabled, 100, 5) == NetworkDebuggerState::Disabled);
    REQUIRE_FALSE(debugger.Request(Source, disabled.revision, NetworkCaptureAction::Pause));
    debugger.Detach();
    REQUIRE(NetworkDebuggerService::Assess(debugger.Snapshot(), 100, 5) == NetworkDebuggerState::Detached);
    REQUIRE(debugger.Begin({1, 3, 3, 5}, true));
    const auto source = debugger.Source();
    REQUIRE(NetworkDebuggerService::Assess(debugger.Snapshot(), 100, 5) == NetworkDebuggerState::Stale);
    REQUIRE(debugger.Publish(source, 100));
    REQUIRE(NetworkDebuggerService::Assess(debugger.Snapshot(), 105, 5) == NetworkDebuggerState::Live);
    REQUIRE(NetworkDebuggerService::Assess(debugger.Snapshot(), 106, 5) == NetworkDebuggerState::Stale);
    REQUIRE(NetworkDebuggerService::Assess(debugger.Snapshot(), 99, 5) == NetworkDebuggerState::Stale);
    bool recorded = true, published = true;
    std::thread other{[&] {
        recorded = debugger.Observe(source, NetworkConnectionRecord{MakeConnectionHandle(), NetworkTransportEventKind::Connected});
        published = debugger.Publish(source, 102);
    }};
    other.join();
    REQUIRE_FALSE(recorded);
    REQUIRE_FALSE(published);
    REQUIRE(debugger.Snapshot().publishedNanoseconds == 100);
    REQUIRE_FALSE(debugger.Publish(source, 99));
    NetworkMetricSnapshot foreign;
    foreign.ownerGeneration = 99;
    REQUIRE_FALSE(debugger.Publish(source, 101, &foreign));
}

TEST_CASE("Real session and tick-alignment producers publish generation-fenced diagnostics", "[network][debugger][producer]") {
    NetworkDebugger debugger;
    REQUIRE(debugger.Begin(Source, true));
    auto sessionResult = PeerSessionLifecycle::Create(MakeConnectionHandle(), NetworkOperationGeneration::Create(7).Value(),
                                                      {10, 20, 30, 100, 20}, nullptr, &debugger);
    REQUIRE(sessionResult.HasValue());
    auto session = std::move(sessionResult).Value();
    REQUIRE(session.BeginNegotiation(MakeConnectionHandle(), NetworkOperationGeneration::Create(7).Value(), 1).HasValue());
    REQUIRE(debugger.Publish(Source, 100));
    REQUIRE(debugger.Snapshot().connections.records[0].peerSessionGeneration == 7);
    REQUIRE_FALSE(debugger.Snapshot().connections.records[0].gameplayAdmitted);
    CHECK_FALSE(debugger.Snapshot().connections.records[0].protocol.IsValid());
    HandshakeSelection agreed;
    agreed.connection = MakeConnectionHandle();
    agreed.sessionGeneration = NetworkOperationGeneration::Create(7).Value();
    agreed.protocol = ProtocolId::Create(27).Value();
    agreed.version = {1, 4};
    agreed.schemaFingerprint = 42;
    agreed.transport.capabilityRevision = 1;
    agreed.transport.admittedDelivery[static_cast<std::size_t>(DeliveryPolicy::ReliableOrdered)] = true;
    agreed.transport.channelCount = 2;
    agreed.transport.maximumMessageBytes = 1024;
    REQUIRE(session.AcceptNegotiation(agreed, 2).HasValue());
    REQUIRE(debugger.Publish(Source, 100));
    const auto negotiated = debugger.Snapshot().connections.records[1];
    CHECK(negotiated.protocol == agreed.protocol);
    CHECK(negotiated.version == agreed.version);
    CHECK_FALSE(negotiated.gameplayAdmitted);
    auto mapperResult =
        NetworkTickAlignment::Create(MakeConnectionHandle(), NetworkOperationGeneration::Create(7).Value(), {8, 2, 3}, &debugger);
    REQUIRE(mapperResult.HasValue());
    auto mapper = std::move(mapperResult).Value();
    REQUIRE(mapper.Observe({MakeConnectionHandle(), NetworkOperationGeneration::Create(7).Value(), 1, 1, 0, 100, 2}).HasValue());
    REQUIRE(mapper.Advance(1).HasValue());
    REQUIRE(debugger.Publish(Source, 101));
    REQUIRE(debugger.Snapshot().prediction.size == 1);
    REQUIRE(debugger.Snapshot().prediction.records[0].localTick == 1);
    REQUIRE(debugger.Snapshot().prediction.records[0].hasMapping);
    debugger.Detach();
    REQUIRE(debugger.Begin({1, 3, 3, 5}, true));
    REQUIRE(mapper.Advance(2).HasValue());
    REQUIRE(debugger.Publish(debugger.Source(), 102));
    REQUIRE(debugger.Snapshot().prediction.size == 0);
}

TEST_CASE("Real loopback measurements reach the application projection without synthetic preview values", "[network][debugger][producer]") {
    Application::NetworkDebuggerService service;
    REQUIRE(service.Begin(9, 4, true, NetworkDiagnosticProvider::Deterministic));
    const auto source = service.Producer().Source();
    NetworkMetrics metrics{source.session, true, &service.Producer()};
    auto created = DeterministicTransport::Create(TestSupport::DebuggerLoopbackDescriptor(), &metrics, &service.Producer());
    REQUIRE(created.HasValue());
    auto transport = std::move(created).Value();
    REQUIRE(transport.Open(MakeConnectionHandle()).HasValue());
    std::array<DeterministicTransportEvent, 2> events;
    REQUIRE(transport.Advance(1, events).HasValue());
    const std::array payload{std::byte{1}, std::byte{2}, std::byte{3}};
    REQUIRE(
        transport.Send(MakeConnectionHandle(), ChannelId::Create(0, 2).Value(), TransportTrafficClass::Reliable, 0, payload).HasValue());
    REQUIRE(transport.Advance(2, events).Value() == 1);
    REQUIRE(metrics.Publish());
    const auto metricSnapshot = metrics.Snapshot();
    REQUIRE(service.Publish(source, &metricSnapshot));
    auto live = service.Query();
    REQUIRE(live.state == Application::NetworkDebuggerState::Live);
    REQUIRE(live.snapshot.metrics.bytes[0][0] == 3);
    REQUIRE(live.snapshot.metrics.bytes[1][0] == 3);
    REQUIRE(live.snapshot.connections.size == 2);
    REQUIRE(live.snapshot.connections.records[1].event == NetworkTransportEventKind::PacketReceived);
    REQUIRE(live.snapshot.connections.records[1].bytes == 3);
    REQUIRE(live.snapshot.provider == NetworkDiagnosticProvider::Deterministic);
    REQUIRE(service.Request(source, live.snapshot.revision, NetworkCaptureAction::Clear));
    REQUIRE(service.Publish(source));
    const auto cleared = service.Query().snapshot;
    REQUIRE(cleared.capture.size == 0);
    CHECK(cleared.lastClearRevision == cleared.revision);
    CHECK(live.snapshot.lastClearRevision == 0);
    REQUIRE(service.Publish(source));
    CHECK(service.Query().snapshot.lastClearRevision == cleared.revision);
    service.Producer().Detach();
    REQUIRE(service.Begin(9, 5, true, NetworkDiagnosticProvider::Deterministic));
    REQUIRE(
        transport.Send(MakeConnectionHandle(), ChannelId::Create(0, 2).Value(), TransportTrafficClass::Reliable, 0, payload).HasValue());
    REQUIRE(transport.Advance(3, events).Value() == 1);
    REQUIRE(service.Publish(service.Producer().Source()));
    REQUIRE(service.Query().snapshot.connections.size == 0);
    CHECK(service.Query().snapshot.lastClearRevision == 0);
    REQUIRE_FALSE(service.Request(source, live.snapshot.revision, NetworkCaptureAction::Pause));
    service.Producer().Detach();
    REQUIRE(service.Query().state == Application::NetworkDebuggerState::Detached);
    (void)transport.Shutdown();
    REQUIRE(metrics.Close());
}

TEST_CASE("A delayed measurement cannot roll back a live debugger publication", "[network][debugger][metrics]") {
    NetworkDebugger debugger;
    REQUIRE(debugger.Begin(Source, true));
    NetworkMetrics metrics{Source.session, true};
    REQUIRE(metrics.Publish());
    const auto early = metrics.Snapshot();
    REQUIRE(metrics.RecordMessage(NetworkMetricDirection::Sent, NetworkMetricCategory::Transport, 95));
    REQUIRE(metrics.Publish());
    const auto latest = metrics.Snapshot();
    REQUIRE(debugger.Publish(Source, 100, &latest));
    CHECK_FALSE(debugger.Publish(Source, 101, &early));
    CHECK(debugger.Snapshot().metrics.bytes[0][0] == 95);
}

TEST_CASE("Traffic windows exclude duplicate publications, saturated counters and replacement owners", "[network][debugger][metrics]") {
    NetworkDebugger debugger;
    REQUIRE(debugger.Begin(Source, true));
    NetworkMetrics metrics{Source.session, true};
    REQUIRE(metrics.SetQueueDepth(NetworkMetricQueue::Outbound, 0));
    REQUIRE(metrics.SetActiveConnections(0));
    REQUIRE(metrics.Publish());
    auto sample = metrics.Snapshot();
    CHECK(sample.queueObserved[1]);
    CHECK_FALSE(sample.queueObserved[0]);
    CHECK(sample.activeConnectionsObserved);
    REQUIRE(debugger.Publish(Source, 10, &sample));
    REQUIRE(debugger.Publish(Source, 20, &sample));
    CHECK(debugger.Snapshot().metricNanoseconds == 10);
    CHECK(debugger.Snapshot().traffic.elapsedNanoseconds == 0);
    REQUIRE(metrics.RecordMessage(NetworkMetricDirection::Sent, NetworkMetricCategory::Transport, 95));
    REQUIRE(metrics.RecordMessage(NetworkMetricDirection::Received, NetworkMetricCategory::Transport, 43));
    REQUIRE(metrics.RecordMessage(NetworkMetricDirection::Sent, NetworkMetricCategory::Rpc, 30));
    REQUIRE(metrics.Publish());
    sample = metrics.Snapshot();
    REQUIRE(debugger.Publish(Source, 50, &sample));
    const auto window = debugger.Snapshot().traffic;
    CHECK(window.elapsedNanoseconds == 40);
    CHECK(window.sentBytes == 95);
    CHECK(window.receivedBytes == 43);
    REQUIRE(debugger.Publish(Source, 60));
    CHECK(debugger.Snapshot().metricNanoseconds == 50);
    ++sample.revision;
    REQUIRE(debugger.Publish(Source, 60, &sample));
    CHECK(debugger.Snapshot().traffic.sentBytes == 0);
    CHECK(debugger.Snapshot().traffic.elapsedNanoseconds == 10);
    ++sample.revision;
    sample.saturated = true;
    REQUIRE(debugger.Publish(Source, 70, &sample));
    CHECK(debugger.Snapshot().traffic.elapsedNanoseconds == 0);
    REQUIRE(debugger.Begin({1, 3, 3, 5}, true));
    CHECK_FALSE(debugger.Publish(debugger.Source(), 80, &sample));
    CHECK(debugger.Snapshot().metricNanoseconds == 0);
}

TEST_CASE("Session traffic retains eight consecutive measured intervals without averaging rates", "[network][debugger][metrics]") {
    NetworkDebugger debugger;
    REQUIRE(debugger.Begin(Source, true));
    NetworkMetrics metrics{Source.session, true};
    std::uint64_t now = 100;
    REQUIRE(metrics.Publish());
    auto sample = metrics.Snapshot();
    REQUIRE(debugger.Publish(Source, now, &sample));
    CHECK(debugger.Snapshot().recentIntervals == 0);
    for (std::uint64_t i = 1; i <= 10; ++i) {
        REQUIRE(metrics.RecordMessage(NetworkMetricDirection::Sent, NetworkMetricCategory::Transport, 10));
        REQUIRE(metrics.RecordMessage(NetworkMetricDirection::Received, NetworkMetricCategory::Transport, i));
        REQUIRE(metrics.RecordMessage(NetworkMetricDirection::Received, NetworkMetricCategory::Rpc, 900));
        REQUIRE(metrics.Publish());
        sample = metrics.Snapshot();
        now += 10 * i;
        REQUIRE(debugger.Publish(Source, now, &sample));
        CHECK(debugger.Snapshot().recentIntervals == (i < 8 ? i : 8));
    }
    const auto full = debugger.Snapshot();
    CHECK(full.traffic.elapsedNanoseconds == 100);
    CHECK(full.recentTraffic.elapsedNanoseconds == 520);
    CHECK(full.recentTraffic.sentBytes == 80);
    CHECK(full.recentTraffic.receivedBytes == 52);

    REQUIRE(debugger.Publish(Source, ++now, &sample));
    REQUIRE(debugger.Publish(Source, ++now));
    CHECK(debugger.Snapshot().recentIntervals == 8);
    CHECK(debugger.Snapshot().recentTraffic.elapsedNanoseconds == 520);
    SECTION("same timestamp") {
        ++sample.revision;
        REQUIRE(debugger.Publish(Source, now, &sample));
        ++sample.revision;
        REQUIRE(debugger.Publish(Source, now, &sample));
    }
    SECTION("counter restart") {
        ++sample.revision;
        sample.bytes[0][0] = 0;
        REQUIRE(debugger.Publish(Source, ++now, &sample));
    }
    SECTION("saturation") {
        ++sample.revision;
        sample.saturated = true;
        REQUIRE(debugger.Publish(Source, ++now, &sample));
    }
    SECTION("disabled measurements") {
        ++sample.revision;
        sample.enabled = false;
        REQUIRE(debugger.Publish(Source, ++now, &sample));
    }
    SECTION("closed owner") {
        ++sample.revision;
        sample.closed = true;
        REQUIRE(debugger.Publish(Source, ++now, &sample));
    }
    SECTION("new source") {
        REQUIRE(debugger.Begin({1, 3, 3, 5}, true));
    }
    const auto reset = debugger.Snapshot();
    CHECK(reset.recentIntervals == 0);
    CHECK(reset.recentTraffic.elapsedNanoseconds == 0);
    CHECK(reset.recentTraffic.sentBytes == 0);
    CHECK(reset.recentTraffic.receivedBytes == 0);
    CHECK(full.recentTraffic.receivedBytes == 52);
    if (!sample.closed) {
        const auto source = debugger.Source();
        if (!sample.enabled || sample.saturated || sample.ownerGeneration != source.session) {
            sample.ownerGeneration = source.session;
            sample.enabled = true;
            sample.saturated = false;
            ++sample.revision;
            REQUIRE(debugger.Publish(source, ++now, &sample));
            CHECK(debugger.Snapshot().recentIntervals == 0);
        }
        ++sample.revision;
        sample.bytes[0][0] += 2;
        REQUIRE(debugger.Publish(source, ++now, &sample));
        const auto fresh = debugger.Snapshot();
        CHECK(fresh.recentIntervals == 1);
        CHECK(fresh.recentTraffic.elapsedNanoseconds == 1);
        CHECK(fresh.recentTraffic.sentBytes == 2);
        CHECK(fresh.recentTraffic.receivedBytes == 0);
    }
}

TEST_CASE("Contradictory connection observations cannot enter either debugger history", "[network][debugger][producer]") {
    NetworkDebugger debugger;
    REQUIRE(debugger.Begin(Source, true));
    const auto connection = MakeConnectionHandle();
    using enum NetworkTransportEventKind;
    CHECK_FALSE(debugger.Observe(Source, NetworkConnectionRecord{connection, ListenerReady}));
    CHECK_FALSE(debugger.Observe(Source, NetworkConnectionRecord{connection, Connected, 0, 0, true}));
    CHECK_FALSE(debugger.Observe(Source, NetworkConnectionRecord{connection, Closed, 0, 7, true}));
    CHECK_FALSE(debugger.Observe(Source, NetworkConnectionRecord{connection, Failed, 0, 7, true}));
    CHECK_FALSE(debugger.Observe(Source, NetworkConnectionRecord{connection, PacketReceived, 32, 7, true}));
    CHECK_FALSE(debugger.Observe(Source, NetworkConnectionRecord{connection, Connected, 32}));
    REQUIRE(debugger.Observe(Source, NetworkConnectionRecord{connection, PacketReceived, 0}));
    REQUIRE(debugger.Observe(Source, NetworkConnectionRecord{connection, Connected, 0, 7, true, ProtocolId::Create(27).Value(), {1, 4}}));
    REQUIRE(debugger.Publish(Source, 1));
    const auto result = debugger.Snapshot();
    CHECK(result.connections.size == 2);
    CHECK(result.capture.size == 2);
}

TEST_CASE("Capture commands cannot freshen obsolete metrics", "[network][debugger][metrics]") {
    Application::NetworkDebuggerService service;
    REQUIRE(service.Begin(7, 8, true));
    const auto source = service.Producer().Source();
    NetworkMetrics metrics{source.session, true};
    REQUIRE(metrics.Publish());
    const auto measured = metrics.Snapshot();
    REQUIRE(service.Producer().Publish(source, 1, &measured));
    REQUIRE(service.Publish(source, &measured));
    CHECK(service.Query().state == Application::NetworkDebuggerState::Live);
    CHECK_FALSE(service.Query().metricsFresh);
    REQUIRE(metrics.Publish());
    const auto next = metrics.Snapshot();
    REQUIRE(service.Publish(source, &next));
    CHECK(service.Query().metricsFresh);
}

TEST_CASE("A resumed network clock cannot report measured prediction timing until a fresh sample", "[network][debugger][producer]") {
    NetworkDebugger debugger;
    REQUIRE(debugger.Begin(Source, true));
    const auto connection = MakeConnectionHandle();
    const auto session = NetworkOperationGeneration::Create(7).Value();
    auto mapper = NetworkTickAlignment::Create(connection, session, {8, 2, 3}, &debugger).Value();
    REQUIRE(mapper.Observe({connection, session, 1, 1, 0, 100, 2}).HasValue());
    REQUIRE(mapper.Advance(1).HasValue());
    SECTION("Game pause") {
        REQUIRE(mapper.Pause().HasValue());
        REQUIRE(mapper.Resume().HasValue());
    }
    SECTION("Platform suspension") {
        REQUIRE(mapper.Suspend().HasValue());
        REQUIRE(mapper.ResumeFromSuspend().HasValue());
    }
    const auto resumed = mapper.Advance(2).Value();
    CHECK(resumed.hasMapping);
    CHECK(resumed.retainedSamples == 0);
    REQUIRE(debugger.Publish(Source, 1));
    const auto pending = debugger.Snapshot().prediction.records[1];
    CHECK(pending.localTick == 2);
    CHECK(pending.connection == connection);
    CHECK(pending.peerSessionGeneration == session.Value());
    CHECK(pending.clockEpoch == resumed.clockEpoch);
    CHECK(pending.clockEpoch != debugger.Snapshot().prediction.records[0].clockEpoch);
    CHECK_FALSE(pending.hasMapping);
    REQUIRE(mapper.Observe({connection, session, resumed.clockEpoch, 2, 2, 104, 2}).HasValue());
    REQUIRE(mapper.Advance(3).HasValue());
    REQUIRE(debugger.Publish(Source, 2));
    const auto fresh = debugger.Snapshot().prediction.records[2];
    CHECK(fresh.hasMapping);
    CHECK_FALSE(fresh.stale);
    CHECK(fresh.sampleAgeTicks == 1);
    CHECK(fresh.clockEpoch == pending.clockEpoch);
    REQUIRE(mapper.Advance(4).HasValue());
    REQUIRE(mapper.Advance(5).HasValue());
    REQUIRE(debugger.Publish(Source, 3));
    const auto stale = debugger.Snapshot().prediction.records[4];
    CHECK(stale.hasMapping);
    CHECK(stale.stale);
    CHECK(stale.sampleAgeTicks == 3);
}

TEST_CASE("Identical timing samples retain their exact session across reconnect", "[network][debugger][producer]") {
    NetworkDebugger debugger;
    REQUIRE(debugger.Begin(Source, true));
    const auto connection = MakeConnectionHandle();
    const auto first = NetworkOperationGeneration::Create(7).Value();
    const auto second = NetworkOperationGeneration::Create(8).Value();
    auto mapper = NetworkTickAlignment::Create(connection, first, {8, 2, 3}, &debugger).Value();
    REQUIRE(mapper.Observe({connection, first, 1, 1, 0, 100, 2}).HasValue());
    REQUIRE(mapper.Advance(1).HasValue());
    REQUIRE(mapper.Disconnect().HasValue());
    auto replacement = connection;
    SECTION("same connection") {}
    SECTION("reused slot") {
        replacement = connection.NextGeneration().Value();
    }
    REQUIRE(mapper.Replace(replacement, second).HasValue());
    const auto epoch = mapper.Snapshot().clockEpoch;
    REQUIRE(mapper.Observe({replacement, second, epoch, 1, 0, 100, 2}).HasValue());
    REQUIRE(mapper.Advance(1).HasValue());
    REQUIRE(debugger.Publish(Source, 1));
    const auto snapshot = debugger.Snapshot();
    REQUIRE(snapshot.prediction.size == 2);
    const auto &prior = snapshot.prediction.records[0];
    const auto &current = snapshot.prediction.records[1];
    CHECK(prior.localTick == current.localTick);
    CHECK(prior.serverTick == current.serverTick);
    CHECK(prior.connection == connection);
    CHECK(current.connection == replacement);
    CHECK(prior.peerSessionGeneration == first.Value());
    CHECK(current.peerSessionGeneration == second.Value());
    CHECK(prior.clockEpoch == 1);
    CHECK(current.clockEpoch == epoch);
    REQUIRE(snapshot.capture.size == 2);
    CHECK_FALSE(snapshot.capture.records[1].connection.IsValid());
}

TEST_CASE("Partial timing origins cannot enter history or evict unattributed observations", "[network][debugger]") {
    NetworkDebugger debugger;
    REQUIRE(debugger.Begin(Source, true));
    REQUIRE(debugger.Observe(Source, NetworkPredictionRecord{.localTick = 42}));
    for (unsigned mask = 1; mask < 7; ++mask) {
        CAPTURE(mask);
        NetworkPredictionRecord record{.localTick = 43};
        if (mask & 1)
            record.connection = MakeConnectionHandle();
        if (mask & 2)
            record.peerSessionGeneration = 3;
        if (mask & 4)
            record.clockEpoch = 5;
        CHECK_FALSE(debugger.Observe(Source, record));
    }
    REQUIRE(debugger.Publish(Source, 1));
    CHECK(debugger.Snapshot().prediction.size == 1);
    CHECK(debugger.Snapshot().capture.size == 1);
}
