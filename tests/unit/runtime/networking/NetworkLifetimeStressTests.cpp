#include "AllocationProbe.h"
#include "Horo/Network/NetworkErrors.h"
#include "Horo/Network/NetworkIoService.h"
#include "Horo/Network/NetworkLifecycle.h"

#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <memory>
#include <semaphore>
#include <thread>
#include <utility>

namespace Horo::Network::Qualification {
    namespace {
        using namespace std::chrono_literals;

        /** @brief Pause inside a real poll after publication. Only the service's stop signal should release this worker. */
        struct BlockedPoll final : INetworkIoPollSource {
            explicit BlockedPoll(PacketBufferPool &buffers) : pool(buffers) {}

            Result<void> PublishPacket(const NetworkIoCompletionProducer &producer) const {
                constexpr std::array bytes{std::byte{42}};
                auto buffer = pool.Acquire(bytes);
                if (buffer.HasError())
                    return Result<void>::Failure(buffer.ErrorValue());
                auto packet =
                    NetworkIoCompletion::MakePacket(ConnectionHandle::Create(0, 1).Value(), ChannelId{}, std::move(buffer).Value());
                if (packet.HasError())
                    return Result<void>::Failure(packet.ErrorValue());
                return producer.Publish(std::move(packet).Value());
            }

            Result<void> Poll(const NetworkIoCompletionProducer &producer, std::size_t, const CancellationToken &) noexcept override {
                const auto first = PublishPacket(producer);
                const auto second = PublishPacket(producer);
                queued.release();
                if (!wake.try_acquire_for(5s))
                    return Result<void>::Failure(MakeError(NetworkErrors::NetworkIoPollStale));
                const auto late = PublishPacket(producer);
                fenced = late.HasError() && late.ErrorValue().code.Value() == NetworkErrors::TransportShuttingDown.code.Value();
                if (first.HasError() || second.HasError())
                    return Result<void>::Failure(MakeError(NetworkErrors::NetworkIoCompletionInvalid));
                return Result<void>::Success();
            }

            void RequestStop() noexcept override {
                if (++stops == 1)
                    wake.release();
            }

            void Shutdown() noexcept override {
                ++shutdowns;
                shutdownAfterPoll = fenced;
            }

            PacketBufferPool &pool;
            std::binary_semaphore queued{0}, wake{0};
            std::atomic_bool fenced{};
            bool shutdownAfterPoll{};
            unsigned stops{}, shutdowns{};
        };

        /** @brief Close from the first owner callback, retaining its packet while the service purges the second. */
        struct ClosingConsumer final : INetworkIoCompletionConsumer {
            explicit ClosingConsumer(NetworkIoService &owner) : service(owner) {}

            void Consume(NetworkIoCompletion completion) noexcept override {
                ++calls;
                service.Shutdown();
                intact = completion.Sequence() == 1 && completion.Payload().size() == 1 && completion.Payload().front() == std::byte{42};
            }

            NetworkIoService &service;
            unsigned calls{};
            bool intact{};
        };

        constexpr std::uint32_t Slots = 32;
        constexpr std::uint32_t Generations = 128;
        constexpr std::size_t DrainBudget = 4;
        static_assert(Slots % DrainBudget == 0);

        /** @brief Each scripted connection has exactly one independent asynchronous close operation. */
        NetworkOperationGeneration OperationFor(ConnectionHandle handle) {
            return NetworkOperationGeneration::Create(static_cast<std::uint64_t>(handle.Generation()) * Slots + handle.Slot() + 1).Value();
        }

        struct ClosePoll final : INetworkIoPollSource {
            Result<void> Poll(const NetworkIoCompletionProducer &producer, std::size_t budget,
                              const CancellationToken &) noexcept override {
                for (std::uint32_t slot = 0; slot < budget; ++slot) {
                    auto completion = NetworkIoCompletion::MakeOperation(NetworkIoCompletionKind::OperationSucceeded,
                                                                         ConnectionHandle::Create(slot, generation).Value());
                    auto result = producer.Publish(std::move(completion).Value());
                    if (result.HasError())
                        return result;
                }
                return Result<void>::Success();
            }

            void RequestStop() noexcept override {}

            void Shutdown() noexcept override {}

            std::uint32_t generation{1};
        };

        /** @brief Apply by the original full identity. Odd generations are cancelled and replaced before drain. */
        struct CloseConsumer final : INetworkIoCompletionConsumer {
            void Consume(NetworkIoCompletion completion) noexcept override {
                const auto handle = completion.Connection();
                const auto result = registry.CompleteConnection(handle, OperationFor(handle), closed);
                const auto expected = ConnectionHandle::Create(static_cast<std::uint32_t>(delivered % Slots),
                                                               static_cast<std::uint32_t>(delivered / Slots + 1))
                                          .Value();
                ++delivered;
                ordered &= completion.Sequence() == delivered && handle == expected;
                if (result.HasValue())
                    ++completed;
                else if (result.ErrorValue().code.Value() == NetworkErrors::NetworkLifecycleOperationStale.code.Value())
                    ++stale;
            }

            NetworkLifecycleRegistry registry{NetworkLifecycleRegistry::Create({1, Slots}).Value()};
            NetworkLifecycleTerminal closed{NetworkLifecycleTerminal::Create(NetworkLifecycleTerminalKind::Closed).Value()};
            std::uint64_t delivered{}, completed{}, stale{};
            bool ordered{true};
        };

        bool PrepareCloseBatch(NetworkLifecycleRegistry &registry, std::uint32_t generation) {
            for (std::uint32_t slot = 0; slot < Slots; ++slot) {
                const auto handle = ConnectionHandle::Create(slot, generation).Value();
                const auto operation = OperationFor(handle);
                if (registry.AdmitConnection(handle, operation, false, 1'000).HasError() ||
                    registry.RequestConnectionClose(handle, operation).HasError())
                    return false;
            }
            return true;
        }

        /** @brief The first terminal must survive the losing completion or cancellation, even when every slot is reused. */
        bool CheckTerminals(NetworkLifecycleRegistry &registry, std::uint32_t generation, bool cancelFirst) {
            for (std::uint32_t slot = 0; slot < Slots; ++slot) {
                const auto handle = ConnectionHandle::Create(slot, generation).Value();
                const auto cancel = registry.CancelConnection(handle, OperationFor(handle));
                if (cancel.HasValue() != cancelFirst)
                    return false;
                if (cancel.HasError() && cancel.ErrorValue().code.Value() != NetworkErrors::TerminalAlreadyResolved.code.Value())
                    return false;
                const auto snapshot = registry.Connection(handle);
                const auto expected = cancelFirst ? NetworkLifecycleTerminalKind::Cancelled : NetworkLifecycleTerminalKind::Closed;
                if (snapshot.HasError() || !snapshot.Value().terminal || snapshot.Value().terminal->Kind() != expected)
                    return false;
            }
            return true;
        }

        /** @brief A late operation cannot be relabelled with the new handle even if both identities name the same slot. */
        bool RejectRelabelledOperations(CloseConsumer &consumer, std::uint32_t retired) {
            for (std::uint32_t slot = 0; slot < Slots; ++slot) {
                const auto old = ConnectionHandle::Create(slot, retired).Value();
                const auto current = old.NextGeneration().Value();
                const auto result = consumer.registry.CompleteConnection(current, OperationFor(old), consumer.closed);
                if (result.HasValue() || result.ErrorValue().code.Value() != NetworkErrors::NetworkLifecycleOperationStale.code.Value())
                    return false;
                const auto snapshot = consumer.registry.Connection(current);
                if (snapshot.HasError() || snapshot.Value().terminal || snapshot.Value().operation != OperationFor(current) ||
                    snapshot.Value().state != NetworkConnectionState::Closing)
                    return false;
            }
            return true;
        }

        bool DrainBatch(NetworkIoService &service, CloseConsumer &consumer) {
            for (std::size_t remaining = Slots; remaining != 0; remaining -= DrainBudget) {
                const auto drained = service.DrainOwnerThread(consumer, DrainBudget);
                if (drained.HasError() || drained.Value() != DrainBudget || service.QueuedCompletions() != remaining - DrainBudget)
                    return false;
            }
            return true;
        }

        /** @brief Measure only successful publication and dispatch for zero-allocation checks. Error objects are transient. */
        bool RunGeneration(NetworkIoService &service, ClosePoll &source, CloseConsumer &consumer) {
            const auto generation = source.generation;
            const bool cancelFirst = generation % 2 != 0;
            if (cancelFirst && !PrepareCloseBatch(consumer.registry, generation))
                return false;
            {
                Tests::AllocationProbe::ScopedMeasurement publication;
                if (service.PollBackendAtTick(generation, Slots).HasError() || publication.Snapshot().requests != 0)
                    return false;
            }
            const auto overflow = service.PollBackendAtTick(generation, 1);
            if (overflow.HasValue() || overflow.ErrorValue().code.Value() != NetworkErrors::NetworkIoCompletionQueueFull.code.Value() ||
                service.QueuedCompletions() != Slots)
                return false;
            if (cancelFirst) {
                if (!CheckTerminals(consumer.registry, generation, true) || !PrepareCloseBatch(consumer.registry, generation + 1))
                    return false;
                return DrainBatch(service, consumer) && RejectRelabelledOperations(consumer, generation);
            }
            {
                Tests::AllocationProbe::ScopedMeasurement dispatch;
                if (!DrainBatch(service, consumer) || dispatch.Snapshot().requests != 0)
                    return false;
            }
            return CheckTerminals(consumer.registry, generation, false);
        }
    }  // namespace

    TEST_CASE("Owner shutdown during a packet callback fences a blocked poll and reclaims every lease",
              "[network][qualification][lifetime]") {
        for (const bool trace : {false, true}) {
            CAPTURE(trace);
            for (unsigned iteration = 0; iteration < 16; ++iteration) {
                auto pool = PacketBufferPool::Create({3, 8, 8}).Value();
                auto backend = std::make_unique<BlockedPoll>(pool);
                auto &poll = *backend;
                auto service = NetworkIoService::Create(std::move(backend), {3, 3, 2, trace}).Value();
                ClosingConsumer consumer{*service};
                bool returned{};
                std::jthread worker([&] {
                    returned = service->PollBackendAtTick(1, 3).HasValue();
                });
                const bool published = poll.queued.try_acquire_for(5s);
                const auto outstanding = pool.Outstanding();
                const auto drained = service->DrainOwnerThread(consumer, 2);
                service->Shutdown();
                worker.join();
                REQUIRE(published);
                REQUIRE(returned);
                CHECK(outstanding == 2);
                REQUIRE(drained.HasValue());
                CHECK(drained.Value() == 1);
                CHECK(consumer.intact);
                CHECK(poll.shutdownAfterPoll);
                CHECK(poll.stops == 1);
                CHECK(poll.shutdowns == 1);
                CHECK(service->QueuedCompletions() == 0);
                CHECK(service->DrainOwnerThread(consumer, 1).HasError());
                CHECK(consumer.calls == 1);
                CHECK(pool.Outstanding() == 0);
            }
        }
    }

    TEST_CASE("Bounded completion churn preserves first terminals across recycled connection slots", "[network][qualification][lifetime]") {
        for (const bool trace : {false, true}) {
            CAPTURE(trace);
            auto backend = std::make_unique<ClosePoll>();
            auto &source = *backend;
            auto service = NetworkIoService::Create(std::move(backend), {Slots, Slots, DrainBudget, trace}).Value();
            CloseConsumer consumer;
            std::array<Tests::AllocationProbe::LiveAllocation, 64> storage{};
            for (std::uint32_t generation = 1; generation <= Generations; ++generation) {
                CAPTURE(generation);
                source.generation = generation;
                Tests::AllocationProbe::LiveMeasurement memory;
                bool valid{};
                {
                    Tests::AllocationProbe::ScopedLiveMeasurement live{storage};
                    valid = RunGeneration(*service, source, consumer);
                    memory = live.Snapshot();
                }
                REQUIRE(valid);
                CHECK_FALSE(memory.incomplete);
                CHECK(memory.liveBytes == 0);
                CHECK(memory.liveUsableBytes == 0);
            }
            constexpr auto total = Slots * Generations;
            CHECK(consumer.ordered);
            CHECK(consumer.delivered == total);
            CHECK(consumer.completed == total / 2);
            CHECK(consumer.stale == total / 2);
            service->Shutdown();
            std::array<NetworkTraceRecord, NetworkTraceCapacity> records{};
            const auto history = service->DrainTrace(records);
            CHECK(history.copied == (trace ? NetworkTraceCapacity : 0));
            CHECK(history.dropped == (trace ? total - NetworkTraceCapacity : 0));
            CHECK(service->DrainTrace(records).copied == 0);
        }
    }
}  // namespace Horo::Network::Qualification
