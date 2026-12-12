#include "AllocationProbe.h"
#include "Horo/Network/DeterministicTransport.h"
#include "Horo/Network/NetworkChaosScenario.h"
#include "Horo/Network/NetworkErrors.h"
#include "TransportQualificationContract.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace Horo::Network::Qualification {
    namespace {
        DeterministicTransportDescriptor Descriptor(const DeterministicTransportMode mode) {
            return {
                .mode = mode,
                .maximumScheduledDeliveries = 32,
                .maximumPayloadBytes = 32,
                .maximumChannels = 2,
                .budgetCapacity = {1, 8, 128},
                .budgetPolicy = {.contractVersion = 1,
                                 .revision = 1,
                                 .maximumActiveConnections = 1,
                                 .maximumQueuedMessages = 8,
                                 .maximumQueuedBytes = 128,
                                 .maximumQueuedMessagesPerConnection = 8,
                                 .maximumQueuedBytesPerConnection = 128,
                                 .maximumMessagesPerTick = 8,
                                 .maximumBytesPerTick = 128,
                                 .maximumMessagesPerConnectionPerTick = 8,
                                 .maximumBytesPerConnectionPerTick = 128,
                                 .saturationGraceTicks = 2},
                .scenario = {.contractVersion = 1, .revision = 1, .seed = 0x1109, .latencyTicks = 1, .maximumFragmentBytes = 4},
            };
        }

        DeterministicTransportDescriptor MeasurementDescriptor(const std::size_t messages, const std::size_t payloadBytes) {
            auto descriptor = Descriptor(DeterministicTransportMode::Loopback);
            descriptor.maximumScheduledDeliveries = messages;
            descriptor.budgetCapacity = {1, messages, messages * payloadBytes};
            descriptor.budgetPolicy.maximumQueuedMessages = messages;
            descriptor.budgetPolicy.maximumQueuedMessagesPerConnection = messages;
            descriptor.budgetPolicy.maximumQueuedBytes = messages * payloadBytes;
            descriptor.budgetPolicy.maximumQueuedBytesPerConnection = messages * payloadBytes;
            descriptor.budgetPolicy.maximumMessagesPerTick = messages;
            descriptor.budgetPolicy.maximumMessagesPerConnectionPerTick = messages;
            descriptor.budgetPolicy.maximumBytesPerTick = messages * payloadBytes;
            descriptor.budgetPolicy.maximumBytesPerConnectionPerTick = messages * payloadBytes;
            descriptor.scenario.maximumFragmentBytes = payloadBytes;
            return descriptor;
        }

        class DeterministicDriver final : public Driver {
        public:
            explicit DeterministicDriver(const DeterministicTransportMode mode)
                : transport_([&] {
                      auto created = DeterministicTransport::Create(Descriptor(mode));
                      REQUIRE(created.HasValue());
                      return std::move(created).Value();
                  }()),
                  connection_(ConnectionHandle::Create(0, 1).Value()) {
                REQUIRE(transport_.Open(connection_).HasValue());
                std::array<DeterministicTransportEvent, 1> empty{};
                REQUIRE(transport_.Advance(1, empty).Value() == 0);
            }

            [[nodiscard]] std::size_t MaximumMessageBytes() const override {
                return 32;
            }

            [[nodiscard]] std::uint32_t MaximumChannels() const override {
                return 2;
            }

            [[nodiscard]] bool Send(const std::uint32_t channel, const std::span<const std::byte> bytes) override {
                const auto id = ChannelId::Create(channel, 3);
                REQUIRE(id.HasValue());
                const auto sent = transport_.Send(connection_, id.Value(), TransportTrafficClass::Reliable, 0, bytes);
                if (stopped_) {
                    REQUIRE(sent.HasError());
                    REQUIRE(sent.ErrorValue().code.Value() == NetworkErrors::TransportShuttingDown.code.Value());
                } else if (channel >= MaximumChannels() || bytes.size() > MaximumMessageBytes()) {
                    REQUIRE(sent.HasError());
                    REQUIRE(sent.ErrorValue().code.Value() == NetworkErrors::TransportBudgetInvalid.code.Value());
                }
                return sent.HasValue() && sent.Value().copyCount == 1;
            }

            [[nodiscard]] std::vector<Packet> Receive(const std::size_t expected) override {
                std::array<DeterministicTransportEvent, 32> events{};
                const auto count = transport_.Advance(++tick_, events);
                REQUIRE(count.HasValue());
                std::vector<Packet> packets;
                for (std::size_t index = 0; index < count.Value(); ++index) {
                    const auto &event = events[index];
                    REQUIRE(event.kind == DeterministicTransportEventKind::Packet);
                    if (event.fragmentIndex == 0)
                        packets.push_back({event.channel.Value(), {}});
                    REQUIRE_FALSE(packets.empty());
                    REQUIRE(event.fragmentIndex < event.fragmentCount);
                    packets.back().bytes.insert(packets.back().bytes.end(), event.payload.begin(), event.payload.end());
                }
                REQUIRE(packets.size() == expected);
                return packets;
            }

            void Shutdown() override {
                static_cast<void>(transport_.Shutdown());
                stopped_ = true;
            }

        private:
            DeterministicTransport transport_;
            ConnectionHandle connection_;
            std::uint64_t tick_{1};
            bool stopped_{};
        };
    }  // namespace

    TEST_CASE("Loopback transport meets the unchanged qualification delivery contract", "[network][qualification][loopback]") {
        DeterministicDriver driver(DeterministicTransportMode::Loopback);
        VerifyDeliveryAndBounds(driver);
    }

    TEST_CASE("Simulated transport without configured impairment meets the unchanged qualification delivery contract",
              "[network][qualification][simulated]") {
        DeterministicDriver driver(DeterministicTransportMode::Simulated);
        VerifyDeliveryAndBounds(driver);
    }

    TEST_CASE("Loopback reliable saturation reports rejection and preserves every accepted packet",
              "[network][qualification][saturation]") {
        auto created = DeterministicTransport::Create(Descriptor(DeterministicTransportMode::Loopback));
        REQUIRE(created.HasValue());
        auto transport = std::move(created).Value();
        const auto connection = ConnectionHandle::Create(0, 1).Value();
        const auto channel = ChannelId::Create(0, 2).Value();
        REQUIRE(transport.Open(connection).HasValue());
        std::array<DeterministicTransportEvent, 8> events{};
        REQUIRE(transport.Advance(1, events).Value() == 0);
        const std::array payload{std::byte{0x42}};
        for (std::size_t index = 0; index < 8; ++index)
            REQUIRE(transport.Send(connection, channel, TransportTrafficClass::Reliable, 0, payload).Value().copyCount == 1);
        const auto overflow = transport.Send(connection, channel, TransportTrafficClass::Reliable, 0, payload);
        REQUIRE(overflow.HasError());
        REQUIRE(overflow.ErrorValue().code.Value() == NetworkErrors::TransportReliableBackpressure.code.Value());
        REQUIRE(transport.Advance(2, events).Value() == 8);
        for (const auto &event : events) {
            REQUIRE(event.kind == DeterministicTransportEventKind::Packet);
            REQUIRE(event.payload.size() == 1);
            REQUIRE(event.payload.front() == payload.front());
        }
        REQUIRE(transport.Advance(3, events).Value() == 0);
        REQUIRE(transport.Send(connection, channel, TransportTrafficClass::Reliable, 0, payload).HasValue());
        REQUIRE(transport.Shutdown() == 1);
        REQUIRE(transport.Shutdown() == 0);
    }

    TEST_CASE("Bounded owner output postpones rather than silently loses accepted fragments", "[network][qualification][saturation]") {
        auto created = DeterministicTransport::Create(Descriptor(DeterministicTransportMode::Loopback));
        REQUIRE(created.HasValue());
        auto transport = std::move(created).Value();
        const auto connection = ConnectionHandle::Create(0, 1).Value();
        const auto channel = ChannelId::Create(0, 2).Value();
        REQUIRE(transport.Open(connection).HasValue());
        std::array<DeterministicTransportEvent, 1> output{};
        REQUIRE(transport.Advance(1, output).Value() == 0);
        const std::array payload{std::byte{0x11}, std::byte{0x22}, std::byte{0x33}, std::byte{0x44}, std::byte{0x55}};
        REQUIRE(transport.Send(connection, channel, TransportTrafficClass::Reliable, 0, payload).Value().fragmentCount == 2);
        REQUIRE(transport.Send(connection, channel, TransportTrafficClass::Reliable, 0, payload).Value().fragmentCount == 2);
        for (std::uint64_t tick = 2; tick <= 5; ++tick) {
            REQUIRE(transport.Advance(tick, output).Value() == 1);
            REQUIRE(output[0].fragmentIndex == (tick - 2) % 2);
            REQUIRE(output[0].fragmentCount == 2);
        }
        REQUIRE(transport.Advance(6, output).Value() == 0);
        REQUIRE(transport.Shutdown() == 0);
    }

    TEST_CASE("Simulated complete-message loss is an explicit disposition", "[network][qualification][loss]") {
        auto descriptor = Descriptor(DeterministicTransportMode::Simulated);
        descriptor.scenario.lossPerTenThousand = 10'000;
        auto created = DeterministicTransport::Create(descriptor);
        REQUIRE(created.HasValue());
        auto transport = std::move(created).Value();
        const auto connection = ConnectionHandle::Create(0, 1).Value();
        const auto channel = ChannelId::Create(0, 2).Value();
        REQUIRE(transport.Open(connection).HasValue());
        std::array<DeterministicTransportEvent, 8> events{};
        REQUIRE(transport.Advance(1, events).Value() == 0);
        const std::array payload{std::byte{0x11}, std::byte{0x22}};
        const auto lost = transport.Send(connection, channel, TransportTrafficClass::Reliable, 0, payload);
        REQUIRE(lost.Value().outcome == DeterministicSendOutcome::SimulatedLoss);
        REQUIRE(lost.Value().copyCount == 0);
        REQUIRE(transport.Advance(2, events).Value() == 0);
        REQUIRE(transport.Shutdown() == 0);
    }

    TEST_CASE("Simulated duplication counts both accepted delivery copies", "[network][qualification][loss]") {
        auto descriptor = Descriptor(DeterministicTransportMode::Simulated);
        descriptor.scenario.duplicatePerTenThousand = 10'000;
        auto duplicated = DeterministicTransport::Create(descriptor);
        REQUIRE(duplicated.HasValue());
        auto second = std::move(duplicated).Value();
        const auto connection = ConnectionHandle::Create(0, 1).Value();
        const auto channel = ChannelId::Create(0, 2).Value();
        std::array<DeterministicTransportEvent, 8> events{};
        const std::array payload{std::byte{0x11}, std::byte{0x22}};
        REQUIRE(second.Open(connection).HasValue());
        REQUIRE(second.Advance(1, events).Value() == 0);
        const auto sent = second.Send(connection, channel, TransportTrafficClass::Reliable, 0, payload);
        REQUIRE(sent.Value().outcome == DeterministicSendOutcome::ScheduledWithDuplicate);
        REQUIRE(sent.Value().copyCount == 2);
        REQUIRE(second.Advance(2, events).Value() == 2);
        REQUIRE(second.Shutdown() == 0);
    }

    TEST_CASE("Loopback declared workload reports owner-thread allocation latency throughput and shutdown",
              "[network][qualification][measurement]") {
        // Measurement domain: global C++ new/new[] in this test process. C malloc,
        // backend-native allocations and Catch assertion/reporting are excluded.
        constexpr std::size_t messages = 128;
        constexpr std::size_t payloadBytes = 32;
        auto created = DeterministicTransport::Create(MeasurementDescriptor(messages, payloadBytes));
        REQUIRE(created.HasValue());
        auto transport = std::move(created).Value();
        const auto connection = ConnectionHandle::Create(0, 1).Value();
        const auto channel = ChannelId::Create(0, 2).Value();
        REQUIRE(transport.Open(connection).HasValue());
        std::array<DeterministicTransportEvent, messages> events{};
        REQUIRE(transport.Advance(1, events).Value() == 0);
        const std::array<std::byte, payloadBytes> payload{};
        const auto allocationsBefore = Horo::Tests::AllocationProbe::Count();
        const auto start = std::chrono::steady_clock::now();
        for (std::size_t index = 0; index < messages; ++index) {
            const auto accepted = transport.Send(connection, channel, TransportTrafficClass::Reliable, 0, payload);
            if (accepted.HasError() || accepted.Value().copyCount != 1)
                FAIL("Declared loopback workload failed admission");
        }
        const auto sent = std::chrono::steady_clock::now();
        const auto delivered = transport.Advance(2, events);
        const auto received = std::chrono::steady_clock::now();
        const auto allocations = Horo::Tests::AllocationProbe::Count() - allocationsBefore;
        REQUIRE(delivered.Value() == messages);
        const auto shutdownStart = std::chrono::steady_clock::now();
        const auto discardedAtShutdown = transport.Shutdown();
        const auto stopped = std::chrono::steady_clock::now();
        REQUIRE(discardedAtShutdown == 0);
        const auto sendUs = std::chrono::duration_cast<std::chrono::microseconds>(sent - start).count();
        const auto deliveryUs = std::chrono::duration_cast<std::chrono::microseconds>(received - sent).count();
        const auto shutdownUs = std::chrono::duration_cast<std::chrono::microseconds>(stopped - shutdownStart).count();
        std::cout << "HORO-1109 loopback workload: " << messages << " x " << payloadBytes << " B; C++ allocations=" << allocations
                  << "; send_us=" << sendUs << "; delivery_us=" << deliveryUs << "; shutdown_us=" << shutdownUs
                  << "; send_messages_per_second=" << (sendUs > 0 ? messages * 1'000'000 / sendUs : 0) << '\n';
    }

    namespace {
        NetworkChaosScope ChaosScope(const std::uint64_t generation = 2) {
            return {NetworkOperationGeneration::Create(1).Value(), NetworkOperationGeneration::Create(generation).Value()};
        }

        NetworkChaosScenarioDescriptor ChaosDescriptor(const std::span<const ConnectionHandle> topology,
                                                       const std::span<const NetworkChaosAction> timeline = {},
                                                       const std::span<const NetworkChaosCheckpoint> checkpoints = {}) {
            return {.profile = NetworkChaosProfile::Test,
                    .scope = ChaosScope(),
                    .revision = 1,
                    .durationTicks = 10,
                    .transport = Descriptor(DeterministicTransportMode::Simulated),
                    .topology = topology,
                    .timeline = timeline,
                    .checkpoints = checkpoints};
        }

        struct ChaosPacket final {
            std::uint64_t tick;
            DeterministicTransportEventKind kind;
            ConnectionHandle connection;
            std::uint64_t sequence;
            std::size_t fragment;
            std::vector<std::byte> bytes;
            bool operator==(const ChaosPacket &) const = default;
        };

        /** @brief Replay the fixed send schedule and retain owned event bytes for an exact second-run comparison. */
        std::vector<ChaosPacket> ReplayScriptedChaosTraffic(const NetworkChaosScenarioDescriptor &descriptor) {
            const auto connection = descriptor.topology.front();
            auto created = NetworkChaosScenario::Create(descriptor);
            REQUIRE(created.HasValue());
            auto scenario = std::move(created).Value();
            std::vector<ChaosPacket> trace;
            const std::array payload{std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}, std::byte{5}};
            for (std::uint64_t tick = 1; tick <= 10; ++tick) {
                std::array<DeterministicTransportEvent, 16> events{};
                const auto result = scenario.Advance(ChaosScope(), tick, events);
                REQUIRE(result.HasValue());
                for (const auto &event : std::span{events}.first(result.Value()))
                    trace.push_back({tick,
                                     event.kind,
                                     event.connection,
                                     event.sequence,
                                     event.fragmentIndex,
                                     {event.payload.begin(), event.payload.end()}});
                if (tick == 1 || tick == 3 || tick == 4 || tick == 5 || tick == 8) {
                    const auto active = tick == 8 ? connection.NextGeneration().Value() : connection;
                    const auto sent = scenario.Send(ChaosScope(), active, ChannelId{}, TransportTrafficClass::Reliable, 0, payload);
                    REQUIRE(sent.HasValue());
                    if (tick == 4)
                        REQUIRE(sent.Value().outcome == DeterministicSendOutcome::SimulatedLoss);
                }
            }
            REQUIRE(scenario.Evidence().checkpoints == 2);
            REQUIRE(scenario.Evidence().actions == descriptor.timeline.size());
            REQUIRE(scenario.Advance(ChaosScope(), 11, {}).HasError());
            return trace;
        }

        /** @brief Reject restart generation wrap before any scenario connection is opened. */
        void RequireExhaustedRestartRejected(NetworkChaosScenarioDescriptor descriptor) {
            const std::array exhausted{ConnectionHandle::Create(0, std::numeric_limits<std::uint32_t>::max()).Value()};
            const std::array timeline{NetworkChaosAction{1, NetworkChaosActionKind::Restart, exhausted[0]}};
            descriptor.topology = exhausted;
            descriptor.timeline = timeline;
            REQUIRE(NetworkChaosScenario::Create(descriptor).HasError());
        }

        /** @brief Reject a replacement that would invalidate the scenario's prepared fragment storage. */
        void RequireFragmentStorageChangeRejected(NetworkChaosScenarioDescriptor descriptor) {
            auto replacement = descriptor.transport.scenario;
            ++replacement.revision;
            ++replacement.maximumFragmentBytes;
            const std::array timeline{NetworkChaosAction{1, NetworkChaosActionKind::Impairment, {}, replacement}};
            descriptor.timeline = timeline;
            REQUIRE(NetworkChaosScenario::Create(descriptor).HasError());
        }
    }  // namespace

    TEST_CASE("Chaos timeline replays seed topology impairments and expected checkpoints", "[network][qualification][chaos]") {
        const auto connection = ConnectionHandle::Create(0, 1).Value();
        const std::array topology{connection};
        auto loss = Descriptor(DeterministicTransportMode::Simulated).scenario;
        loss.revision = 2;
        loss.lossPerTenThousand = 10'000;
        auto duplicate = loss;
        duplicate.revision = 3;
        duplicate.lossPerTenThousand = 0;
        duplicate.duplicatePerTenThousand = 10'000;
        duplicate.reorderPerTenThousand = 10'000;
        duplicate.jitterTicks = 1;
        const std::array timeline{NetworkChaosAction{1, NetworkChaosActionKind::Stall},
                                  NetworkChaosAction{3, NetworkChaosActionKind::Resume},
                                  NetworkChaosAction{4, NetworkChaosActionKind::Impairment, {}, loss},
                                  NetworkChaosAction{5, NetworkChaosActionKind::Impairment, {}, duplicate},
                                  NetworkChaosAction{7, NetworkChaosActionKind::Disconnect, connection},
                                  NetworkChaosAction{8, NetworkChaosActionKind::Restart, connection}};
        const std::array checkpoints{NetworkChaosCheckpoint{3, 2, 0, 2}, NetworkChaosCheckpoint{4, 4, 0, 3}};
        const auto descriptor = ChaosDescriptor(topology, timeline, checkpoints);
        const auto first = ReplayScriptedChaosTraffic(descriptor);
        REQUIRE(first == ReplayScriptedChaosTraffic(descriptor));
        REQUIRE_FALSE(first.empty());
    }

    TEST_CASE("Chaos stalls retain bounded work and restart fences stale and foreign sessions", "[network][qualification][chaos]") {
        const auto connection = ConnectionHandle::Create(0, 1).Value();
        const std::array topology{connection};
        const std::array timeline{NetworkChaosAction{1, NetworkChaosActionKind::Stall},
                                  NetworkChaosAction{3, NetworkChaosActionKind::Disconnect, connection},
                                  NetworkChaosAction{4, NetworkChaosActionKind::Resume},
                                  NetworkChaosAction{4, NetworkChaosActionKind::Restart, connection}};
        auto created = NetworkChaosScenario::Create(ChaosDescriptor(topology, timeline));
        REQUIRE(created.HasValue());
        auto scenario = std::move(created).Value();
        std::array<DeterministicTransportEvent, 16> events{};
        REQUIRE(scenario.Advance(ChaosScope(), 1, events).Value() == 0);
        const std::array payload{std::byte{0x42}};
        for (std::size_t index = 0; index < 8; ++index)
            REQUIRE(scenario.Send(ChaosScope(), connection, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasValue());
        REQUIRE(scenario.Advance(ChaosScope(), 2, events).Value() == 0);
        REQUIRE(scenario.Send(ChaosScope(), connection, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasError());
        const auto before = scenario.Evidence();
        REQUIRE(scenario.Advance(ChaosScope(99), 3, events).HasError());
        REQUIRE(scenario.Send(ChaosScope(99), connection, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasError());
        REQUIRE(scenario.Close(ChaosScope(99), connection).HasError());
        REQUIRE(scenario.Evidence() == before);
        REQUIRE(scenario.Advance(ChaosScope(), 3, events).Value() == 0);
        REQUIRE(scenario.Advance(ChaosScope(), 4, events).Value() == 1);
        REQUIRE(events[0].kind == DeterministicTransportEventKind::Disconnected);
        REQUIRE(events[0].connection == connection);
        REQUIRE(scenario.Send(ChaosScope(), connection, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasError());
        REQUIRE(scenario.Send(ChaosScope(), connection.NextGeneration().Value(), ChannelId{}, TransportTrafficClass::Reliable, 0, payload)
                    .HasValue());
        REQUIRE(scenario.Advance(ChaosScope(), 5, events).Value() == 1);
        REQUIRE(events[0].connection == connection.NextGeneration().Value());
        REQUIRE(scenario.Evidence().packets == 1);
        REQUIRE(scenario.Shutdown() == 0);
        REQUIRE(scenario.Shutdown() == 0);
        REQUIRE(scenario.Advance(ChaosScope(), 6, events).HasError());
    }

    TEST_CASE("Restart without a preceding disconnect returns the real old terminal before next generation traffic",
              "[network][qualification][chaos]") {
        const auto old = ConnectionHandle::Create(0, 1).Value();
        const auto next = old.NextGeneration().Value();
        const std::array topology{old};
        const std::array timeline{NetworkChaosAction{2, NetworkChaosActionKind::Restart, old}};
        auto descriptor = ChaosDescriptor(topology, timeline);
        descriptor.maximumEventsPerTick = 1;
        auto created = NetworkChaosScenario::Create(descriptor);
        REQUIRE(created.HasValue());
        auto scenario = std::move(created).Value();
        std::array<DeterministicTransportEvent, 1> events{};
        const std::array payload{std::byte{1}};
        REQUIRE(scenario.Advance(ChaosScope(), 1, events).Value() == 0);
        REQUIRE(scenario.Send(ChaosScope(), old, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasValue());
        REQUIRE(scenario.Advance(ChaosScope(), 2, events).Value() == 1);
        REQUIRE(events[0].kind == DeterministicTransportEventKind::Disconnected);
        REQUIRE(events[0].connection == old);
        REQUIRE(scenario.Send(ChaosScope(), old, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasError());
        REQUIRE(scenario.Send(ChaosScope(), next, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasValue());
        REQUIRE(scenario.Advance(ChaosScope(), 3, events).Value() == 1);
        REQUIRE(events[0].kind == DeterministicTransportEventKind::Packet);
        REQUIRE(events[0].connection == next);
    }

    TEST_CASE("Restart admission waits through stalls and a saturated single event drain", "[network][qualification][chaos]") {
        const auto old = ConnectionHandle::Create(0, 1).Value();
        const auto next = old.NextGeneration().Value();
        const auto other = ConnectionHandle::Create(1, 1).Value();
        const std::array topology{old, other};
        const std::array timeline{NetworkChaosAction{1, NetworkChaosActionKind::Stall},
                                  NetworkChaosAction{3, NetworkChaosActionKind::Restart, old},
                                  NetworkChaosAction{4, NetworkChaosActionKind::Resume}};
        auto descriptor = ChaosDescriptor(topology, timeline);
        descriptor.maximumEventsPerTick = 1;
        descriptor.transport.budgetCapacity.maximumConnections = 2;
        descriptor.transport.budgetPolicy.maximumActiveConnections = 2;
        auto created = NetworkChaosScenario::Create(descriptor);
        REQUIRE(created.HasValue());
        auto scenario = std::move(created).Value();
        std::array<DeterministicTransportEvent, 1> events{};
        const std::array payload{std::byte{1}};
        REQUIRE(scenario.Advance(ChaosScope(), 1, events).Value() == 0);
        REQUIRE(scenario.Send(ChaosScope(), other, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasValue());
        REQUIRE(scenario.Advance(ChaosScope(), 2, events).Value() == 0);
        REQUIRE(scenario.Advance(ChaosScope(), 3, {}).HasError());
        REQUIRE(scenario.Advance(ChaosScope(), 3, events).Value() == 0);
        REQUIRE(scenario.Send(ChaosScope(), next, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasError());
        REQUIRE(scenario.Advance(ChaosScope(), 4, events).Value() == 1);
        REQUIRE(events[0].connection == other);
        REQUIRE(scenario.Send(ChaosScope(), next, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasError());
        REQUIRE(scenario.Advance(ChaosScope(), 5, events).Value() == 1);
        REQUIRE(events[0].kind == DeterministicTransportEventKind::Disconnected);
        REQUIRE(events[0].connection == old);
        REQUIRE(scenario.Send(ChaosScope(), next, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasValue());
        REQUIRE(scenario.Send(ChaosScope(), old, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasError());
        REQUIRE(scenario.Advance(ChaosScope(), 6, events).Value() == 1);
        REQUIRE(events[0].connection == next);
    }

    TEST_CASE("Insufficient event buffers preserve restart actions and the original active connection", "[network][qualification][chaos]") {
        const auto old = ConnectionHandle::Create(0, 1).Value();
        const std::array topology{old};
        const std::array timeline{NetworkChaosAction{2, NetworkChaosActionKind::Restart, old}};
        auto descriptor = ChaosDescriptor(topology, timeline);
        descriptor.maximumEventsPerTick = 2;
        auto created = NetworkChaosScenario::Create(descriptor);
        REQUIRE(created.HasValue());
        auto scenario = std::move(created).Value();
        std::array<DeterministicTransportEvent, 2> events{};
        REQUIRE(scenario.Advance(ChaosScope(), 1, events).Value() == 0);
        SECTION("Zero capacity") {
            REQUIRE(scenario.Advance(ChaosScope(), 2, {}).HasError());
        }
        SECTION("Tiny capacity") {
            REQUIRE(scenario.Advance(ChaosScope(), 2, std::span{events}.first(1)).HasError());
        }
        REQUIRE(scenario.Evidence().tick == 1);
        REQUIRE(scenario.Evidence().actions == 0);
        const std::array payload{std::byte{1}};
        REQUIRE(scenario.Send(ChaosScope(), old, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasValue());
        REQUIRE(scenario.Advance(ChaosScope(), 2, events).Value() == 1);
        REQUIRE(events[0].kind == DeterministicTransportEventKind::Disconnected);
        REQUIRE(events[0].connection == old);
    }

    TEST_CASE("Duration shutdown and explicit shutdown cancel a pending restart", "[network][qualification][chaos]") {
        const auto old = ConnectionHandle::Create(0, 1).Value();
        const std::array topology{old};
        const std::array timeline{NetworkChaosAction{1, NetworkChaosActionKind::Stall},
                                  NetworkChaosAction{2, NetworkChaosActionKind::Restart, old}};
        auto descriptor = ChaosDescriptor(topology, timeline);
        descriptor.maximumEventsPerTick = 1;
        descriptor.durationTicks = 3;
        auto created = NetworkChaosScenario::Create(descriptor);
        REQUIRE(created.HasValue());
        auto scenario = std::move(created).Value();
        std::array<DeterministicTransportEvent, 1> events{};
        REQUIRE(scenario.Advance(ChaosScope(), 1, events).Value() == 0);
        REQUIRE(scenario.Advance(ChaosScope(), 2, events).Value() == 0);
        SECTION("Explicit shutdown") {
            REQUIRE(scenario.Shutdown() == 1);
        }
        SECTION("Finite duration") {
            REQUIRE(scenario.Advance(ChaosScope(), 3, events).Value() == 0);
        }
        const std::array payload{std::byte{1}};
        REQUIRE(
            scenario.Send(ChaosScope(), old.NextGeneration().Value(), ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasError());
        REQUIRE(scenario.Advance(ChaosScope(), 4, events).HasError());
        REQUIRE(scenario.Shutdown() == 0);
    }

    TEST_CASE("Pending restart ownership survives moves and explicit close cancels deferred admission", "[network][qualification][chaos]") {
        const auto old = ConnectionHandle::Create(0, 1).Value();
        const std::array topology{old};
        const std::array timeline{NetworkChaosAction{1, NetworkChaosActionKind::Stall},
                                  NetworkChaosAction{2, NetworkChaosActionKind::Restart, old},
                                  NetworkChaosAction{3, NetworkChaosActionKind::Resume}};
        auto descriptor = ChaosDescriptor(topology, timeline);
        descriptor.maximumEventsPerTick = 1;
        auto created = NetworkChaosScenario::Create(descriptor);
        REQUIRE(created.HasValue());
        auto scenario = std::move(created).Value();
        std::array<DeterministicTransportEvent, 1> events{};
        REQUIRE(scenario.Advance(ChaosScope(), 1, events).Value() == 0);
        REQUIRE(scenario.Advance(ChaosScope(), 2, events).Value() == 0);
        auto moved = std::move(scenario);
        REQUIRE(scenario.Shutdown() == 0);
        SECTION("Moved pending owner") {
            REQUIRE(moved.Advance(ChaosScope(), 3, events).Value() == 1);
            REQUIRE(events[0].connection == old);
            const std::array payload{std::byte{1}};
            REQUIRE(moved.Send(ChaosScope(), old.NextGeneration().Value(), ChannelId{}, TransportTrafficClass::Reliable, 0, payload)
                        .HasValue());
        }
        SECTION("Explicit close wins over queued restart") {
            REQUIRE(moved.Close(ChaosScope(), old).HasValue());
            REQUIRE(moved.Advance(ChaosScope(), 3, events).Value() == 1);
            const std::array payload{std::byte{1}};
            REQUIRE(moved.Send(ChaosScope(), old.NextGeneration().Value(), ChannelId{}, TransportTrafficClass::Reliable, 0, payload)
                        .HasError());
        }
    }

    TEST_CASE("Explicit closure fences only the selected slot across scheduled restarts", "[network][qualification][chaos]") {
        const auto closed = ConnectionHandle::Create(1, 3).Value();
        const auto other = ConnectionHandle::Create(0, 5).Value();
        const auto next = other.NextGeneration().Value();
        const std::array topology{closed, other};
        const std::array timeline{NetworkChaosAction{1, NetworkChaosActionKind::Restart, other},
                                  NetworkChaosAction{2, NetworkChaosActionKind::Restart, next},
                                  NetworkChaosAction{3, NetworkChaosActionKind::Restart, closed}};
        auto descriptor = ChaosDescriptor(topology, timeline);
        descriptor.transport.budgetCapacity.maximumConnections = 2;
        descriptor.transport.budgetPolicy.maximumActiveConnections = 2;
        auto scenario = NetworkChaosScenario::Create(descriptor).Value();
        std::array<DeterministicTransportEvent, 16> events{};
        REQUIRE(scenario.Close(ChaosScope(), closed).HasValue());
        REQUIRE(scenario.Advance(ChaosScope(), 1, events).Value() == 2);
        REQUIRE(scenario.RestartedConnection(ChaosScope(), other).Value() == next);
        REQUIRE(scenario.Close(ChaosScope(), other).HasError());
        REQUIRE(scenario.Advance(ChaosScope(), 2, events).Value() == 1);
        CHECK(scenario.RestartedConnection(ChaosScope(), next).Value() == next.NextGeneration().Value());
        REQUIRE(scenario.Advance(ChaosScope(), 3, events).HasError());
        CHECK(scenario.Evidence().actions == 2);
        CHECK(scenario.Advance(ChaosScope(), 4, events).HasError());
    }

    TEST_CASE("Overlapping generation actions terminalize an undrained restart deterministically", "[network][qualification][chaos]") {
        const auto old = ConnectionHandle::Create(0, 1).Value();
        const std::array topology{old};
        const std::array timeline{NetworkChaosAction{1, NetworkChaosActionKind::Stall},
                                  NetworkChaosAction{2, NetworkChaosActionKind::Restart, old},
                                  NetworkChaosAction{3, NetworkChaosActionKind::Restart, old.NextGeneration().Value()}};
        auto descriptor = ChaosDescriptor(topology, timeline);
        descriptor.maximumEventsPerTick = 1;
        auto created = NetworkChaosScenario::Create(descriptor);
        REQUIRE(created.HasValue());
        auto scenario = std::move(created).Value();
        std::array<DeterministicTransportEvent, 1> events{};
        REQUIRE(scenario.Advance(ChaosScope(), 1, events).Value() == 0);
        REQUIRE(scenario.Advance(ChaosScope(), 2, events).Value() == 0);
        const auto failed = scenario.Advance(ChaosScope(), 3, events);
        REQUIRE(failed.HasError());
        REQUIRE(failed.ErrorValue().code.Value() == NetworkChaosErrors::Invalid.code.Value());
        REQUIRE(scenario.Evidence().actions == 2);
        REQUIRE(scenario.Advance(ChaosScope(), 4, events).HasError());
        REQUIRE(scenario.Shutdown() == 0);
    }

    TEST_CASE("Chaos validates hostile replay input before preparing state and fails closed in release profiles",
              "[network][qualification][chaos]") {
        const auto connection = ConnectionHandle::Create(0, 1).Value();
        const std::array topology{connection};
        auto descriptor = ChaosDescriptor(topology);
        SECTION("release disabled") {
            descriptor.profile = NetworkChaosProfile::Disabled;
        }
        SECTION("unknown profile") {
            descriptor.profile = NetworkChaosProfile::Count;
        }
        SECTION("missing scope") {
            descriptor.scope = {};
        }
        SECTION("unbounded duration") {
            descriptor.durationTicks = std::numeric_limits<std::uint64_t>::max();
        }
        SECTION("production or null mode") {
            descriptor.transport.mode = DeterministicTransportMode::Loopback;
        }
        SECTION("duplicate slots") {
            const std::array duplicate{connection, connection.NextGeneration().Value()};
            descriptor.topology = duplicate;
            REQUIRE(NetworkChaosScenario::Create(descriptor).HasError());
            return;
        }
        SECTION("too many events") {
            const std::array<NetworkChaosAction, 129> oversized{};
            descriptor.timeline = oversized;
            REQUIRE(NetworkChaosScenario::Create(descriptor).HasError());
            return;
        }
        SECTION("late malformed lifecycle") {
            const std::array timeline{NetworkChaosAction{1, NetworkChaosActionKind::Stall},
                                      NetworkChaosAction{2, NetworkChaosActionKind::Restart, ConnectionHandle::Create(0, 9).Value()}};
            descriptor.timeline = timeline;
            REQUIRE(NetworkChaosScenario::Create(descriptor).HasError());
            return;
        }
        SECTION("generation exhaustion") {
            RequireExhaustedRestartRejected(descriptor);
            return;
        }
        SECTION("unsafe fragment storage replacement") {
            RequireFragmentStorageChangeRejected(descriptor);
            return;
        }
        REQUIRE(NetworkChaosScenario::Create(descriptor).HasError());
    }

    TEST_CASE("Chaos copied replay metadata survives moves and optional instrumentation is disabled", "[network][qualification][chaos]") {
        const auto connection = ConnectionHandle::Create(0, 1).Value();
        std::array topology{connection};
        std::array timeline{NetworkChaosAction{1, NetworkChaosActionKind::Stall}, NetworkChaosAction{2, NetworkChaosActionKind::Resume}};
        auto descriptor = ChaosDescriptor(topology, timeline);
        descriptor.recordEvidence = false;
        auto created = NetworkChaosScenario::Create(descriptor);
        REQUIRE(created.HasValue());
        auto scenario = std::move(created).Value();
        topology[0] = {};
        timeline[0].kind = NetworkChaosActionKind::Count;
        REQUIRE(scenario.Descriptor().topology[0] == connection);
        REQUIRE(scenario.Descriptor().timeline[0].kind == NetworkChaosActionKind::Stall);
        REQUIRE(scenario.Advance(ChaosScope(), 1, {}).HasError());
        std::array<DeterministicTransportEvent, 16> events{};
        const auto before = Horo::Tests::AllocationProbe::Count();
        const auto first = scenario.Advance(ChaosScope(), 1, events);
        const auto resumed = scenario.Advance(ChaosScope(), 2, events);
        const std::array payload{std::byte{1}};
        const auto sent = scenario.Send(ChaosScope(), connection, ChannelId{}, TransportTrafficClass::Reliable, 0, payload);
        const auto delivered = scenario.Advance(ChaosScope(), 3, events);
        const auto allocated = Horo::Tests::AllocationProbe::Count() - before;
        REQUIRE(first.HasValue());
        REQUIRE(resumed.HasValue());
        REQUIRE(sent.HasValue());
        REQUIRE(delivered.Value() == 1);
        REQUIRE(allocated == 0);
        REQUIRE(scenario.Evidence() == NetworkChaosEvidence{});
    }

    TEST_CASE("Chaos checkpoint mismatch terminates the run and prevents late replay", "[network][qualification][chaos]") {
        const std::array topology{ConnectionHandle::Create(0, 1).Value()};
        const std::array checkpoints{NetworkChaosCheckpoint{1, 1, 0, 0}};
        auto descriptor = ChaosDescriptor(topology, {}, checkpoints);
        descriptor.recordEvidence = false;
        auto created = NetworkChaosScenario::Create(descriptor);
        REQUIRE(created.HasValue());
        auto scenario = std::move(created).Value();
        std::array<DeterministicTransportEvent, 16> events{};
        const auto failed = scenario.Advance(ChaosScope(), 1, events);
        REQUIRE(failed.HasError());
        REQUIRE(failed.ErrorValue().code.Value() == NetworkChaosErrors::CheckpointMismatch.code.Value());
        REQUIRE(scenario.Advance(ChaosScope(), 1, {}).HasError());
        REQUIRE(scenario.Evidence().checkpoints == 0);
    }

    TEST_CASE("Loopback ignores impairment values from a previously selected simulation", "[network][qualification][conditions]") {
        auto descriptor = Descriptor(DeterministicTransportMode::Loopback);
        descriptor.scenario.latencyTicks = 10;
        descriptor.scenario.bandwidthBytesPerTick = 1;
        descriptor.scenario.jitterTicks = 2;
        descriptor.scenario.reorderPerTenThousand = 10'000;
        descriptor.scenario.lossPerTenThousand = 10'000;
        descriptor.scenario.duplicatePerTenThousand = 10'000;
        auto created = DeterministicTransport::Create(descriptor);
        REQUIRE(created.HasValue());
        auto transport = std::move(created).Value();
        const auto connection = ConnectionHandle::Create(0, 1).Value();
        REQUIRE(transport.Open(connection).HasValue());
        std::array<DeterministicTransportEvent, 2> events{};
        REQUIRE(transport.Advance(1, events).Value() == 0);
        const std::array payload{std::byte{1}, std::byte{2}};
        REQUIRE(transport.Send(connection, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).Value().copyCount == 1);
        REQUIRE(transport.Advance(2, events).Value() == 1);
        REQUIRE(transport.Shutdown() == 0);
    }

    TEST_CASE("Simulated serialization charges each fragment and duplicate independently per link",
              "[network][qualification][conditions]") {
        const std::array topology{ConnectionHandle::Create(0, 1).Value(), ConnectionHandle::Create(1, 1).Value()};
        auto descriptor = ChaosDescriptor(topology);
        descriptor.transport.budgetCapacity.maximumConnections = 2;
        descriptor.transport.budgetPolicy.maximumActiveConnections = 2;
        descriptor.transport.scenario.bandwidthBytesPerTick = 2;
        descriptor.transport.scenario.duplicatePerTenThousand = 10'000;
        auto created = NetworkChaosScenario::Create(descriptor);
        REQUIRE(created.HasValue());
        auto scenario = std::move(created).Value();
        std::array<DeterministicTransportEvent, 16> events{};
        REQUIRE(scenario.Advance(ChaosScope(), 1, events).Value() == 0);
        const std::array<std::byte, 5> payload{};
        for (const auto link : topology)
            REQUIRE(scenario.Send(ChaosScope(), link, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).Value().copyCount == 2);

        // At two bytes per tick, copies of [4,1] finish after 4,5,9,10 serialized bytes on each link.
        REQUIRE(scenario.Advance(ChaosScope(), 2, events).Value() == 0);
        for (const auto tick : {3U, 4U}) {
            REQUIRE(scenario.Advance(ChaosScope(), tick, events).Value() == 2);
            REQUIRE(events[0].connection == topology[0]);
            REQUIRE(events[1].connection == topology[1]);
            REQUIRE(events[0].fragmentIndex == tick - 3);
        }
        REQUIRE(scenario.Advance(ChaosScope(), 5, events).Value() == 0);
        REQUIRE(scenario.Advance(ChaosScope(), 6, events).Value() == 4);
        REQUIRE(events[0].sequence == 3);
        REQUIRE(events[1].sequence == 4);
        REQUIRE(events[2].sequence == 7);
        REQUIRE(events[3].sequence == 8);
        REQUIRE(scenario.Shutdown() == 0);
    }

    TEST_CASE("Restart and supersession release obsolete bandwidth reservations", "[network][qualification][conditions]") {
        const auto old = ConnectionHandle::Create(0, 1).Value();
        const std::array topology{old};
        const std::array timeline{NetworkChaosAction{3, NetworkChaosActionKind::Restart, old}};
        auto descriptor = ChaosDescriptor(topology, timeline);
        descriptor.transport.scenario.latencyTicks = 0;
        descriptor.transport.scenario.bandwidthBytesPerTick = 1;
        auto created = NetworkChaosScenario::Create(descriptor);
        REQUIRE(created.HasValue());
        auto scenario = std::move(created).Value();
        std::array<DeterministicTransportEvent, 16> events{};
        REQUIRE(scenario.Advance(ChaosScope(), 1, events).Value() == 0);
        const std::array<std::byte, 8> payload{};
        const std::array latest{std::byte{1}};
        REQUIRE(scenario.Send(ChaosScope(), old, ChannelId{}, TransportTrafficClass::ReplaceableState, 1, payload).HasValue());
        REQUIRE(scenario.Send(ChaosScope(), old, ChannelId{}, TransportTrafficClass::ReplaceableState, 1, latest).Value().outcome ==
                DeterministicSendOutcome::Replaced);
        REQUIRE(scenario.Advance(ChaosScope(), 2, events).Value() == 1);
        REQUIRE(events[0].payload.front() == latest.front());
        REQUIRE(scenario.Send(ChaosScope(), old, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasValue());
        REQUIRE(scenario.Advance(ChaosScope(), 3, events).Value() == 1);
        REQUIRE(events[0].kind == DeterministicTransportEventKind::Disconnected);
        const auto next = scenario.RestartedConnection(ChaosScope(), old).Value();
        REQUIRE(scenario.Send(ChaosScope(), next, ChannelId{}, TransportTrafficClass::Reliable, 0, latest).HasValue());
        REQUIRE(scenario.Advance(ChaosScope(), 4, events).Value() == 1);
        REQUIRE(events[0].connection == next);
        REQUIRE(scenario.Shutdown() == 0);
    }

    TEST_CASE("Live preview presets replay with the same seed while preserving queued fragments", "[network][qualification][conditions]") {
        const std::array topology{ConnectionHandle::Create(0, 1).Value()};
        auto descriptor = ChaosDescriptor(topology);
        descriptor.profile = NetworkChaosProfile::Preview;
        descriptor.recordEvidence = false;
        auto created = NetworkChaosScenario::Create(descriptor);
        REQUIRE(created.HasValue());
        auto preview = std::move(created).Value();
        const NetworkPreviewConditionGrant grant{ChaosScope(), topology[0]};
        const NetworkConditionPreset custom{.latencyTicks = 1, .bandwidthBytesPerTick = 2};
        const std::array presets{custom, NetworkConditionPresets::Blackout, NetworkConditionPresets::Clear};
        const std::array<std::byte, 4> payload{};
        std::array<DeterministicTransportEvent, 16> events{};
        for (std::uint64_t tick = 1; tick <= presets.size(); ++tick) {
            const NetworkPreviewConditionCommand command{ChaosScope(), topology[0], tick, tick, presets[tick - 1]};
            const auto before = Horo::Tests::AllocationProbe::Count();
            const auto advanced = preview.AdvancePreview(grant, command, events);
            const auto allocated = Horo::Tests::AllocationProbe::Count() - before;
            REQUIRE(allocated == 0);
            REQUIRE(advanced.HasValue());
            REQUIRE(advanced.Value() == (tick == 3 ? 1 : 0));
            const auto sent = preview.Send(ChaosScope(), topology[0], ChannelId{}, TransportTrafficClass::Reliable, 0, payload);
            REQUIRE(sent.HasValue());
            REQUIRE(sent.Value().copyCount == (tick == 2 ? 0 : 1));
        }
        REQUIRE(preview.Advance(ChaosScope(), 4, events).Value() == 1);
        REQUIRE(events[0].sequence == 2);
        REQUIRE(preview.Descriptor().revision == 4);
        REQUIRE(preview.Descriptor().timeline.size() == 3);
        REQUIRE(preview.Evidence() == NetworkChaosEvidence{});
        auto replayResult = NetworkChaosScenario::Create(preview.Descriptor());
        REQUIRE(replayResult.HasValue());
        auto replay = std::move(replayResult).Value();
        for (std::uint64_t tick = 1; tick <= 4; ++tick) {
            REQUIRE(replay.Advance(ChaosScope(), tick, events).Value() == (tick >= 3 ? 1 : 0));
            if (tick >= 3)
                REQUIRE(events[0].sequence == tick - 2);
            if (tick < 4) {
                const auto sent = replay.Send(ChaosScope(), topology[0], ChannelId{}, TransportTrafficClass::Reliable, 0, payload);
                REQUIRE(sent.Value().copyCount == (tick == 2 ? 0 : 1));
            }
        }
    }

    TEST_CASE("Invalid preview edits leave the current tick and replay revision untouched", "[network][qualification][conditions]") {
        const std::array topology{ConnectionHandle::Create(0, 1).Value(), ConnectionHandle::Create(1, 1).Value()};
        auto descriptor = ChaosDescriptor(std::span{topology}.first(1));
        descriptor.profile = NetworkChaosProfile::Preview;
        NetworkPreviewConditionGrant grant{ChaosScope(), topology[0]};
        NetworkPreviewConditionCommand command{ChaosScope(), topology[0], 1, 1, NetworkConditionPresets::Blackout};
        const std::array timeline{NetworkChaosAction{2, NetworkChaosActionKind::Disconnect, topology[0]}};
        SECTION("test profile cannot be controlled") {
            descriptor.profile = NetworkChaosProfile::Test;
        }
        SECTION("owner has granted no link") {
            grant = {};
        }
        SECTION("grant belongs to a replaced session") {
            grant.scope = ChaosScope(3);
        }
        SECTION("command belongs to a replaced session") {
            command.scope = ChaosScope(3);
        }
        SECTION("retired generation") {
            command.connection = topology[0].NextGeneration().Value();
        }
        SECTION("stale revision") {
            command.expectedRevision = 2;
        }
        SECTION("wrong tick") {
            command.tick = 2;
        }
        SECTION("malformed preset") {
            command.preset.lossPerTenThousand = 10'001;
        }
        SECTION("revision exhausted") {
            descriptor.revision = command.expectedRevision = std::numeric_limits<std::uint64_t>::max();
        }
        SECTION("owner grant cannot spill over to another link") {
            descriptor.topology = topology;
            descriptor.transport.budgetCapacity.maximumConnections = 2;
            descriptor.transport.budgetPolicy.maximumActiveConnections = 2;
        }
        SECTION("planned actions cannot be overwritten") {
            descriptor.timeline = timeline;
        }
        auto created = NetworkChaosScenario::Create(descriptor);
        REQUIRE(created.HasValue());
        auto scenario = std::move(created).Value();
        std::array<DeterministicTransportEvent, 16> events{};
        REQUIRE(scenario.AdvancePreview(grant, command, events).HasError());
        REQUIRE(scenario.Descriptor().revision == descriptor.revision);
        REQUIRE(scenario.Descriptor().timeline.size() == descriptor.timeline.size());
        REQUIRE(scenario.Advance(ChaosScope(), 1, events).Value() == 0);
        REQUIRE(scenario.Evidence().actions == 0);
    }

    TEST_CASE("Preview commands follow the live link across restart and stop at close", "[network][qualification][conditions]") {
        const auto old = ConnectionHandle::Create(0, 1).Value();
        const std::array topology{old};
        const std::array timeline{NetworkChaosAction{1, NetworkChaosActionKind::Restart, old}};
        auto descriptor = ChaosDescriptor(topology, timeline);
        descriptor.profile = NetworkChaosProfile::Preview;
        auto created = NetworkChaosScenario::Create(descriptor);
        REQUIRE(created.HasValue());
        auto scenario = std::move(created).Value();
        std::array<DeterministicTransportEvent, 16> events{};
        REQUIRE(scenario.Advance(ChaosScope(), 1, events).Value() == 1);
        const auto next = scenario.RestartedConnection(ChaosScope(), old).Value();
        NetworkPreviewConditionCommand command{ChaosScope(), old, 1, 2, NetworkConditionPresets::Congested};
        REQUIRE(scenario.AdvancePreview({ChaosScope(), old}, command, events).HasError());
        command.connection = next;
        const NetworkPreviewConditionGrant grant{ChaosScope(), next};
        REQUIRE(scenario.AdvancePreview(grant, command, {}).HasError());
        REQUIRE(scenario.AdvancePreview(grant, command, events).Value() == 0);
        REQUIRE(scenario.Close(ChaosScope(), next).HasValue());
        command.expectedRevision = 2;
        command.tick = 3;
        REQUIRE(scenario.AdvancePreview(grant, command, events).HasError());
        REQUIRE(scenario.Advance(ChaosScope(), 3, events).Value() == 1);
        REQUIRE(events[0].connection == next);
        REQUIRE(scenario.Shutdown() == 0);
        REQUIRE(scenario.AdvancePreview(grant, command, events).ErrorValue().code.Value() ==
                NetworkErrors::TransportShuttingDown.code.Value());
    }

    TEST_CASE("Preview replay capacity rejects edits without overwriting the journal", "[network][qualification][conditions]") {
        const std::array topology{ConnectionHandle::Create(0, 1).Value()};
        auto descriptor = ChaosDescriptor(topology);
        descriptor.profile = NetworkChaosProfile::Preview;
        descriptor.durationTicks = 130;
        auto created = NetworkChaosScenario::Create(descriptor);
        REQUIRE(created.HasValue());
        auto preview = std::move(created).Value();
        const NetworkPreviewConditionGrant grant{ChaosScope(), topology[0]};
        std::array<DeterministicTransportEvent, 16> events{};
        for (std::uint64_t tick = 1; tick <= 128; ++tick) {
            const NetworkPreviewConditionCommand command{ChaosScope(), topology[0], tick, tick, NetworkConditionPresets::Congested};
            REQUIRE(preview.AdvancePreview(grant, command, events).HasValue());
        }
        const NetworkPreviewConditionCommand overflow{ChaosScope(), topology[0], 129, 129, NetworkConditionPresets::Clear};
        const auto rejected = preview.AdvancePreview(grant, overflow, events);
        REQUIRE(rejected.HasError());
        REQUIRE(rejected.ErrorValue().code.Value() == NetworkErrors::TransportBudgetCapacityExceeded.code.Value());
        REQUIRE(preview.Descriptor().revision == 129);
        REQUIRE(preview.Descriptor().timeline.size() == 128);
        REQUIRE(preview.Descriptor().timeline.front().tick == 1);
        REQUIRE(preview.Descriptor().timeline.back().tick == 128);
        REQUIRE(preview.Advance(ChaosScope(), 129, events).HasValue());
        REQUIRE(NetworkChaosScenario::Create(preview.Descriptor()).HasValue());
    }

    TEST_CASE("An authorized temporary preview override preserves scheduled conditions and exact replay",
              "[network][qualification][conditions]") {
        const std::array topology{ConnectionHandle::Create(0, 1).Value()};
        auto descriptor = ChaosDescriptor(topology);
        descriptor.profile = NetworkChaosProfile::Preview;
        descriptor.allowPreviewOverrides = true;
        const auto clear = NetworkConditionPresets::Clear.Replacement(descriptor.transport.scenario).Value();
        const auto loss = NetworkConditionPresets::Blackout.Replacement(clear).Value();
        const std::array timeline{NetworkChaosAction{3, NetworkChaosActionKind::Impairment, {}, clear},
                                  NetworkChaosAction{5, NetworkChaosActionKind::Impairment, {}, loss},
                                  NetworkChaosAction{7, NetworkChaosActionKind::Restart, topology.front()}};
        descriptor.timeline = timeline;
        auto preview = NetworkChaosScenario::Create(descriptor).Value();
        const NetworkPreviewConditionGrant grant{ChaosScope(), topology.front()};
        std::array<DeterministicTransportEvent, 16> events{};
        const std::array payload{std::byte{1}};
        const auto run = [&](NetworkChaosScenario &scenario, bool live) {
            for (std::uint64_t tick = 1; tick <= 7; ++tick) {
                const NetworkPreviewConditionCommand command{grant.scope, grant.connection, tick, tick, NetworkConditionPresets::Blackout};
                const auto before = Horo::Tests::AllocationProbe::Count();
                const auto step =
                    live && tick < 3 ? scenario.AdvancePreview(grant, command, events) : scenario.Advance(grant.scope, tick, events);
                const auto allocated = Horo::Tests::AllocationProbe::Count() - before;
                REQUIRE(step.HasValue());
                REQUIRE(allocated == 0);
                CHECK(step.Value() == (tick == 4 || tick == 5 || tick == 7 ? 1 : 0));
                if (tick == 7) {
                    REQUIRE(events.front().kind == DeterministicTransportEventKind::Disconnected);
                    break;
                }
                const auto sent = scenario.Send(grant.scope, grant.connection, ChannelId{}, TransportTrafficClass::Reliable, 0, payload);
                REQUIRE(sent.HasValue());
                CHECK(sent.Value().copyCount == (tick == 3 || tick == 4 ? 1 : 0));
            }
            CHECK(scenario.RestartedConnection(grant.scope, grant.connection).HasValue());
        };
        run(preview, true);
        const auto &journal = preview.Descriptor();
        REQUIRE(journal.timeline.size() == 5);
        CHECK(journal.revision == 3);
        CHECK(journal.timeline[2].tick == 3);
        CHECK(journal.timeline[2].impairment.revision == 4);
        CHECK(journal.timeline[3].impairment.revision == 5);
        CHECK(timeline.front().impairment.revision == 2);
        auto replay = NetworkChaosScenario::Create(journal).Value();
        run(replay, false);
        CHECK(replay.Evidence() == preview.Evidence());
    }

    TEST_CASE("Temporary overrides fail atomically at authored timing, capacity, lifecycle and revision boundaries",
              "[network][qualification][conditions]") {
        const std::array topology{ConnectionHandle::Create(0, 1).Value()};
        auto descriptor = ChaosDescriptor(topology);
        descriptor.profile = NetworkChaosProfile::Preview;
        descriptor.allowPreviewOverrides = true;
        const NetworkPreviewConditionGrant grant{ChaosScope(), topology.front()};
        auto clear = NetworkConditionPresets::Clear.Replacement(descriptor.transport.scenario).Value();
        std::array<NetworkChaosAction, 128> planned{};
        planned.front() = {3, NetworkChaosActionKind::Impairment, {}, clear};
        descriptor.timeline = std::span{planned}.first(1);
        const std::array checkpoints{NetworkChaosCheckpoint{3, 0, 0, 1}};
        SECTION("No host opt-in") {
            descriptor.allowPreviewOverrides = false;
        }
        SECTION("The live tick already belongs to a planned action") {
            planned.front().tick = 1;
        }
        SECTION("A future checkpoint must still observe its exact counters") {
            descriptor.checkpoints = checkpoints;
        }
        SECTION("The selected generation would restart before the restoring preset") {
            planned[1] = planned.front();
            planned[0] = {2, NetworkChaosActionKind::Restart, grant.connection};
            descriptor.timeline = std::span{planned}.first(2);
        }
        SECTION("There is no restoring condition before disconnect") {
            planned.front() = {3, NetworkChaosActionKind::Disconnect, grant.connection};
        }
        SECTION("The last authored revision cannot be incremented") {
            descriptor.transport.scenario.revision = std::numeric_limits<std::uint64_t>::max() - 1;
            planned.front().impairment.revision = std::numeric_limits<std::uint64_t>::max();
        }
        SECTION("No journal storage remains even though nothing has run") {
            for (std::size_t i = 1; i < planned.size(); ++i) {
                ++clear.revision;
                planned[i] = {3, NetworkChaosActionKind::Impairment, {}, clear};
            }
            descriptor.timeline = planned;
        }
        auto result = NetworkChaosScenario::Create(descriptor);
        REQUIRE(result.HasValue());
        auto preview = std::move(result).Value();
        std::array<DeterministicTransportEvent, 16> events{};
        const NetworkPreviewConditionCommand command{grant.scope, grant.connection, 1, 1, NetworkConditionPresets::Blackout};
        REQUIRE(preview.AdvancePreview(grant, command, events).HasError());
        REQUIRE(preview.Descriptor().revision == 1);
        REQUIRE(preview.Descriptor().timeline.size() == descriptor.timeline.size());
        CHECK(preview.Descriptor().timeline.front().impairment.revision == planned.front().impairment.revision);
        CHECK(preview.Evidence().tick == 0);
        for (std::uint64_t tick = 1; tick <= 3; ++tick)
            REQUIRE(preview.Advance(grant.scope, tick, events).HasValue());
        CHECK(preview.Evidence().actions == descriptor.timeline.size());
    }

    TEST_CASE("An admitted lag spike preserves link policy and restores exactly once", "[network][qualification][conditions]") {
        const std::array topology{ConnectionHandle::Create(0, 1).Value()};
        auto descriptor = ChaosDescriptor(topology);
        descriptor.profile = NetworkChaosProfile::Preview;
        descriptor.transport.scenario.bandwidthBytesPerTick = 4;
        const NetworkPreviewConditionGrant grant{descriptor.scope, topology.front()};
        const NetworkPreviewConditionCommand command{grant.scope, grant.connection, 1, 1, {}, true};
        auto scenario = NetworkChaosScenario::Create(descriptor).Value();
        std::array<DeterministicTransportEvent, 16> events{};
        const auto before = Tests::AllocationProbe::Count();
        const auto step = scenario.AdvancePreview(grant, command, events);
        const auto allocated = Tests::AllocationProbe::Count() - before;
        REQUIRE(step.HasValue());
        REQUIRE(allocated == 0);
        const auto journal = scenario.Descriptor();
        REQUIRE(journal.timeline.size() == 2);
        CHECK(journal.revision == 2);
        auto expected = descriptor.transport.scenario;
        ++expected.revision;
        expected.latencyTicks += 4;
        CHECK(journal.timeline[0].impairment == expected);
        ++expected.revision;
        expected.latencyTicks -= 4;
        CHECK(journal.timeline[1].tick == 4);
        CHECK(journal.timeline[1].impairment == expected);
        auto replay = NetworkChaosScenario::Create(journal).Value();
        REQUIRE(replay.Advance(grant.scope, 1, events).HasValue());
        const auto run = [&](NetworkChaosScenario &owner) {
            const std::array payload{std::byte{1}};
            for (std::uint64_t tick = 1; tick <= 7; ++tick) {
                if (tick > 1) {
                    const auto advanced = owner.Advance(grant.scope, tick, events);
                    REQUIRE(advanced.HasValue());
                    CHECK(advanced.Value() == (tick == 5 || tick == 6 ? 1 : 0));
                }
                if (tick == 1 || tick == 4)
                    REQUIRE(owner.Send(grant.scope, grant.connection, ChannelId{}, TransportTrafficClass::Reliable, 0, payload).HasValue());
            }
        };
        run(scenario);
        run(replay);
        CHECK(scenario.Evidence() == replay.Evidence());
        CHECK(scenario.Evidence().actions == 2);
    }

    TEST_CASE("Lag spikes cannot leave an unpaired change or displace authored actions", "[network][qualification][conditions]") {
        const std::array topology{ConnectionHandle::Create(0, 1).Value()};
        auto descriptor = ChaosDescriptor(topology);
        descriptor.profile = NetworkChaosProfile::Preview;
        descriptor.allowPreviewOverrides = true;
        const NetworkPreviewConditionGrant grant{descriptor.scope, topology.front()};
        NetworkPreviewConditionCommand command{grant.scope, grant.connection, 1, 2, {}, true};
        std::array<NetworkChaosAction, 127> actions{};
        SECTION("Only one journal slot remains") {
            auto current = descriptor.transport.scenario;
            for (auto &step : actions) {
                ++current.revision;
                step = {1, NetworkChaosActionKind::Impairment, {}, current};
            }
            descriptor.timeline = actions;
        }
        SECTION("Even a temporary preset grant cannot replace a scheduled action") {
            actions[0] = {3,
                          NetworkChaosActionKind::Impairment,
                          {},
                          NetworkConditionPresets::Clear.Replacement(descriptor.transport.scenario).Value()};
            descriptor.timeline = std::span{actions}.first(1);
        }
        SECTION("A spike cannot also specify a replacement preset") {
            command.preset = NetworkConditionPresets::Congested;
        }
        auto scenario = NetworkChaosScenario::Create(descriptor).Value();
        std::array<DeterministicTransportEvent, 16> events{};
        REQUIRE(scenario.Advance(grant.scope, 1, events).HasValue());
        REQUIRE(scenario.AdvancePreview(grant, command, events).HasError());
        CHECK(scenario.Descriptor().revision == 1);
        CHECK(scenario.Descriptor().timeline.size() == descriptor.timeline.size());
        CHECK(scenario.Evidence().tick == 1);
        CHECK(scenario.Advance(grant.scope, 2, events).HasValue());
    }
}  // namespace Horo::Network::Qualification
