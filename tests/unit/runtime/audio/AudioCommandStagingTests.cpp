#include "AudioCommandTestProbe.h"
#include "Horo/Audio/AudioCommandStaging.h"
#include "Horo/Audio/ScheduledAudioCommandBatch.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <functional>
#include <ranges>
#include <thread>

namespace Horo::Audio {
    namespace {
        AudioRuntimeId Owner() {
            return AudioRuntimeId::Create(17).Value();
        }

        AudioSceneContextHandle Scene(const std::uint32_t slot = 1, const std::uint32_t generation = 1) {
            return {.owner = Owner(), .slot = slot, .generation = generation};
        }

        AudioCommandStagingDescriptor Descriptor() {
            return {.callback = {.owner = Owner(),
                                 .storageIdentity = AudioMemoryPoolId::Create(21).Value(),
                                 .epoch = 5,
                                 .slots = 4,
                                 .criticalSlots = 2,
                                 .budgetBytes = 4096},
                    .ingressIdentity = AudioMemoryPoolId::Create(22).Value(),
                    .ingressSlots = 4,
                    .criticalSlots = 2,
                    .sceneSlots = 4,
                    .ingressBudgetBytes = 4096};
        }

        AudioCommandStaging Staging() {
            auto result = AudioCommandStaging::Create(Descriptor());
            REQUIRE(result.HasValue());
            return std::move(result).Value();
        }

        AudioCommand Start(const AudioSceneContextHandle scene = Scene(), const std::uint32_t voiceSlot = 2) {
            return {.scope = {.owner = Owner(), .epoch = 5, .scene = scene},
                    .payload = AudioStartVoiceCommand{.voice = {.owner = Owner(), .slot = voiceSlot, .generation = 1}}};
        }

        AudioCommand Stop(const AudioSceneContextHandle scene = Scene()) {
            auto command = Start(scene);
            command.payload = AudioStopVoiceCommand{.voice = {.owner = Owner(), .slot = 2, .generation = 1}};
            return command;
        }

        AudioCommand Parameter(const float value) {
            auto command = Start();
            command.payload = AudioSetParameterCommand{.voice = {.owner = Owner(), .slot = 2, .generation = 1},
                                                       .parameter = AudioParameterId::Create(3).Value(),
                                                       .value = value};
            return command;
        }

        struct JoinWorkers {
            std::span<std::thread> workers;
            std::atomic<bool> &stop;
            std::atomic<std::uint32_t> &progress;

            ~JoinWorkers() {
                stop.store(true);
                ++progress;
                progress.notify_all();
                std::ranges::for_each(workers, [](std::thread &worker) {
                    if (worker.joinable()) {
                        worker.join();
                    }
                });
            }
        };

        struct ConcurrentRun {
            static constexpr std::size_t ProducerCount = 4;
            static constexpr std::uint32_t PerProducer = 3000;
            AudioCommandStaging &staging;
            std::atomic<bool> stop{};
            std::atomic<bool> consumerDone{};
            std::atomic<std::uint32_t> progress{};
            std::array<AudioCommandStagingStatus, ProducerCount> failures{};
            std::atomic<std::uint32_t> producersDone{};
            std::array<std::uint32_t, ProducerCount> sent{};
            std::array<std::uint32_t, ProducerCount> received{};
            bool incorrect{};
            std::size_t callbackAllocations{};
            std::size_t callbackFrees{};
            bool closed{};

            void Produce(const std::size_t producer) {
                const auto command = Start(Scene(), static_cast<std::uint32_t>(producer + 10));
                while (!stop.load() && sent[producer] < PerProducer) {
                    const auto before = progress.load();
                    const auto status = staging.Submit(command).status;
                    if (status == AudioCommandStagingStatus::Ok) {
                        ++sent[producer];
                    } else if (status == AudioCommandStagingStatus::OrdinaryFull) {
                        // Only the control pump can free ingress capacity. Avoid competing for its mutex while full.
                        if (!stop.load())
                            progress.wait(before);
                    } else if (status == AudioCommandStagingStatus::Busy) {
                        std::this_thread::yield();
                    } else {
                        failures[producer] = status;
                        break;
                    }
                }
                producersDone.fetch_add(1);
            }

            void Consume() {
                const auto allocated = Test::allocationCount;
                const auto freed = Test::deallocationCount;
                std::uint64_t sequence{};
                AudioCommandRecord record;
                while (!stop.load() && !staging.IsDrained()) {
                    if (!staging.TryConsume(record)) {
                        std::this_thread::yield();
                        continue;
                    }
                    incorrect |= record.sequence != ++sequence;
                    const auto *command = std::get_if<AudioStartVoiceCommand>(&record.command.payload);
                    if (!command) {
                        incorrect = true;
                        continue;
                    }
                    const std::array validSlot{command->voice.slot >= 10, command->voice.slot < 10 + ProducerCount};
                    if (!std::ranges::all_of(validSlot, std::identity{})) {
                        incorrect = true;
                        continue;
                    }
                    ++received[command->voice.slot - 10];
                }
                callbackAllocations = Test::allocationCount - allocated;
                callbackFrees = Test::deallocationCount - freed;
                consumerDone.store(true);
            }

            void Pump() {
                // Only the control thread owns the watchdog. A slow host can still be making progress.
                using Clock = std::chrono::steady_clock;
                constexpr auto stallLimit = std::chrono::seconds(10);
                const auto started = Clock::now();
                const auto deadline = started + std::chrono::seconds(60);
                auto lastPublication = started;
                while (!consumerDone.load()) {
                    const auto now = Clock::now();
                    if (now >= deadline || now - lastPublication >= stallLimit)
                        break;
                    if (staging.Pump(8).published != 0) {
                        lastPublication = now;
                        ++progress;
                        progress.notify_all();
                    }
                    const std::array readyToClose{!closed, producersDone.load() == ProducerCount};
                    if (std::ranges::all_of(readyToClose, std::identity{})) {
                        closed = staging.Close() == AudioCommandStagingStatus::Ok;
                    }
                    std::this_thread::yield();
                }
            }

            void Run() {
                std::array<std::thread, ProducerCount + 1> workers;
                const JoinWorkers join{workers, stop, progress};
                std::ranges::for_each(std::views::iota(std::size_t{0}, ProducerCount), [&](const std::size_t producer) {
                    workers[producer] = std::thread([this, producer] {
                        Produce(producer);
                    });
                });
                workers.back() = std::thread([this] {
                    Consume();
                });
                Pump();
            }
        };

        TEST_CASE("Audio staging rejects invalid dimensions and allocation failure", "[unit][audio][commands]") {
            auto descriptor = Descriptor();
            SECTION("duplicate pools") {
                descriptor.ingressIdentity = descriptor.callback.storageIdentity;
            }
            SECTION("invalid pool") {
                descriptor.ingressIdentity = {};
            }
            SECTION("empty queue") {
                descriptor.ingressSlots = 0;
            }
            SECTION("queue bound") {
                descriptor.ingressSlots = MaximumAudioCommandSlots + 1;
            }
            SECTION("queue power") {
                descriptor.ingressSlots = 3;
            }
            SECTION("reserve empty") {
                descriptor.criticalSlots = 0;
            }
            SECTION("reserve bound") {
                descriptor.criticalSlots = descriptor.ingressSlots;
            }
            SECTION("scenes empty") {
                descriptor.sceneSlots = 0;
            }
            SECTION("scenes bound") {
                descriptor.sceneSlots = MaximumAudioHandleSlots + 1;
            }
            SECTION("budget bound") {
                descriptor.ingressBudgetBytes = MaximumAudioMemoryBytes + 1;
            }
            SECTION("gate budget") {
                descriptor.ingressBudgetBytes = 1;
            }
            SECTION("payload budget") {
                descriptor.ingressBudgetBytes = 100;
            }
            SECTION("callback invalid") {
                descriptor.callback.epoch = 0;
            }
            REQUIRE(AudioCommandStaging::Create(descriptor).HasError());
        }

        TEST_CASE("Audio staging rolls back all preparation allocations", "[unit][audio][commands]") {
            const auto descriptor = Descriptor();
            for (std::size_t failure = 1; failure <= 9; ++failure) {
                Test::failCountdown = failure;
                const auto result = AudioCommandStaging::Create(descriptor);
                Test::failCountdown = 0;
                REQUIRE(result.HasError());
                REQUIRE(result.ErrorValue().code.Value() == AudioErrors::MemoryAllocationFailed.code.Value());
            }
        }

        TEST_CASE("Audio staging preserves stop release unload and reset through both full queues", "[unit][audio][commands]") {
            auto staging = Staging();
            REQUIRE(staging.RegisterScene(Scene()) == AudioCommandStagingStatus::Ok);
            REQUIRE(staging.RegisterScene(Scene(2)) == AudioCommandStagingStatus::Ok);
            REQUIRE(staging.Submit(Start()).sequence == 1);
            REQUIRE(staging.Submit(Start(Scene(2))).sequence == 2);
            REQUIRE(staging.Submit(Start()).status == AudioCommandStagingStatus::OrdinaryFull);
            REQUIRE(staging.Submit(Stop()).sequence == 3);
            auto release = Start();
            release.payload = AudioReleaseResourceCommand{
                .storage = {.owner = Owner(), .pool = AudioMemoryPoolId::Create(99).Value(), .slot = 1, .generation = 1}};
            REQUIRE(staging.Submit(release).sequence == 4);
            REQUIRE(staging.StageSceneUnload(Scene()).status == AudioCommandStagingStatus::CriticalRetry);
            REQUIRE(staging.Submit(Start()).status == AudioCommandStagingStatus::InvalidScene);
            REQUIRE(staging.Submit(Stop()).status == AudioCommandStagingStatus::CriticalRetry);
            REQUIRE(staging.Pump(2).published == 2);
            const auto unload = staging.StageSceneUnload(Scene());
            REQUIRE(unload.sequence == 5);
            REQUIRE(staging.StageSceneUnload(Scene()).status == AudioCommandStagingStatus::AlreadyStaged);
            REQUIRE(staging.AcknowledgeScene(Scene(), 5) == AudioCommandStagingStatus::InvalidScene);
            REQUIRE(staging.StageReset().sequence == 6);
            REQUIRE(staging.StageReset().status == AudioCommandStagingStatus::AlreadyStaged);
            REQUIRE(staging.Submit(Stop()).status == AudioCommandStagingStatus::Closed);
            const auto blocked = staging.Pump(4);
            REQUIRE(blocked.status == AudioCommandStagingStatus::OutputFull);
            REQUIRE(blocked.published == 2);
            AudioCommandRecord output;
            for (std::uint64_t sequence = 1; sequence <= 4; ++sequence) {
                REQUIRE(staging.TryConsume(output));
                REQUIRE(output.sequence == sequence);
            }
            REQUIRE(staging.Pump(4).published == 2);
            REQUIRE(staging.TryConsume(output));
            REQUIRE(output.sequence == 5);
            REQUIRE(std::holds_alternative<AudioSceneUnloadCommand>(output.command.payload));
            REQUIRE(staging.AcknowledgeScene(Scene(), 5) == AudioCommandStagingStatus::Ok);
            REQUIRE(staging.RegisterScene(Scene(1, 2)) == AudioCommandStagingStatus::Closed);
            REQUIRE(staging.TryConsume(output));
            REQUIRE(output.sequence == 6);
            REQUIRE(std::holds_alternative<AudioResetCommand>(output.command.payload));
            REQUIRE(staging.IsDrained());
        }

        TEST_CASE("Audio staging coalesces adjacent parameters without bypassing intervening commands", "[unit][audio][commands]") {
            auto staging = Staging();
            REQUIRE(staging.RegisterScene(Scene()) == AudioCommandStagingStatus::Ok);
            REQUIRE(staging.Submit(Parameter(1.0F)).sequence == 1);
            const auto replacement = staging.Submit(Parameter(2.0F));
            REQUIRE(replacement.status == AudioCommandStagingStatus::Coalesced);
            REQUIRE(replacement.sequence == 2);
            REQUIRE(replacement.replacedSequence == 1);
            REQUIRE(staging.Submit(Start()).sequence == 3);
            REQUIRE(staging.Submit(Parameter(3.0F)).status == AudioCommandStagingStatus::OrdinaryFull);
            REQUIRE(staging.Pump(1).published == 1);
            REQUIRE(staging.Submit(Parameter(4.0F)).sequence == 4);
            AudioCommandRecord output;
            REQUIRE(staging.TryConsume(output));
            REQUIRE(output.sequence == 2);
            REQUIRE(std::get<AudioSetParameterCommand>(output.command.payload).value == 2.0F);
            REQUIRE(staging.Pump(2).published == 2);
            REQUIRE(staging.TryConsume(output));
            REQUIRE(output.sequence == 3);
            REQUIRE(staging.TryConsume(output));
            REQUIRE(output.sequence == 4);
            REQUIRE(std::get<AudioSetParameterCommand>(output.command.payload).value == 4.0F);
            REQUIRE(staging.Close() == AudioCommandStagingStatus::Ok);
            REQUIRE(staging.IsDrained());
        }

        TEST_CASE("Audio staging requires acknowledged retirement before context generation reuse", "[unit][audio][commands]") {
            auto staging = Staging();
            REQUIRE(staging.Submit(Start()).status == AudioCommandStagingStatus::InvalidScene);
            REQUIRE(staging.RegisterScene({}) == AudioCommandStagingStatus::InvalidScene);
            REQUIRE(staging.RegisterScene(Scene(5)) == AudioCommandStagingStatus::InvalidScene);
            REQUIRE(staging.RegisterScene(Scene()) == AudioCommandStagingStatus::Ok);
            REQUIRE(staging.RegisterScene(Scene(1, 2)) == AudioCommandStagingStatus::InvalidScene);
            REQUIRE(staging.StageSceneUnload(Scene()).sequence == 1);
            REQUIRE(staging.Pump(1).published == 1);
            REQUIRE(staging.AcknowledgeScene(Scene(), 2) == AudioCommandStagingStatus::InvalidScene);
            AudioCommandRecord output;
            REQUIRE(staging.TryConsume(output));
            REQUIRE(staging.AcknowledgeScene(Scene(), output.sequence) == AudioCommandStagingStatus::Ok);
            REQUIRE(staging.StageSceneUnload(Scene()).status == AudioCommandStagingStatus::InvalidScene);
            REQUIRE(staging.RegisterScene(Scene()) == AudioCommandStagingStatus::InvalidScene);
            REQUIRE(staging.RegisterScene(Scene(1, 2)) == AudioCommandStagingStatus::Ok);
            REQUIRE(staging.Submit(Start()).status == AudioCommandStagingStatus::InvalidScene);
            REQUIRE(staging.Submit(Start(Scene(1, 2))).status == AudioCommandStagingStatus::Ok);
        }

        TEST_CASE("Audio staging rejects malformed and producer-owned barrier requests", "[unit][audio][commands]") {
            auto staging = Staging();
            REQUIRE(staging.RegisterScene(Scene()) == AudioCommandStagingStatus::Ok);
            auto command = Start();
            SECTION("runtime") {
                command.scope.owner = AudioRuntimeId::Create(18).Value();
            }
            SECTION("epoch") {
                command.scope.epoch = 6;
            }
            SECTION("payload") {
                command.payload = AudioStartVoiceCommand{};
            }
            SECTION("unload") {
                command.payload = AudioSceneUnloadCommand{};
            }
            SECTION("reset") {
                command.scope.scene = {};
                command.payload = AudioResetCommand{};
            }
            REQUIRE(staging.Submit(command).status == AudioCommandStagingStatus::InvalidCommand);
            REQUIRE(staging.Submit(Start()).sequence == 1);
        }

        TEST_CASE("Audio staging reset retry closes ordinary admission without dropping critical work", "[unit][audio][commands]") {
            auto staging = Staging();
            REQUIRE(staging.RegisterScene(Scene()) == AudioCommandStagingStatus::Ok);
            for (std::uint64_t sequence = 1; sequence <= 4; ++sequence) {
                REQUIRE(staging.Submit(Stop()).sequence == sequence);
            }
            REQUIRE(staging.StageReset().status == AudioCommandStagingStatus::CriticalRetry);
            REQUIRE(staging.Submit(Start()).status == AudioCommandStagingStatus::Closed);
            REQUIRE(staging.RegisterScene(Scene(2)) == AudioCommandStagingStatus::Closed);
            REQUIRE(staging.Pump(1).published == 1);
            REQUIRE(staging.Submit(Stop()).sequence == 5);
            REQUIRE(staging.StageReset().status == AudioCommandStagingStatus::CriticalRetry);
            REQUIRE(staging.Pump(1).published == 1);
            REQUIRE(staging.StageReset().sequence == 6);
            REQUIRE(staging.StageSceneUnload(Scene()).status == AudioCommandStagingStatus::Closed);
            AudioCommandRecord output;
            for (std::uint64_t sequence = 1; sequence <= 6; ++sequence) {
                static_cast<void>(staging.Pump(1));
                REQUIRE(staging.TryConsume(output));
                REQUIRE(output.sequence == sequence);
            }
            REQUIRE(staging.IsDrained());
        }

        TEST_CASE("Critical reservation cannot carry ordinary children across a closing gate", "[unit][audio][commands][batch]") {
            auto staging = Staging();
            REQUIRE(staging.RegisterScene(Scene()) == AudioCommandStagingStatus::Ok);
            const AudioMemoryHandle storage{Owner(), AudioMemoryPoolId::Create(23).Value(), 1, 1};
            ScheduledAudioCommandBatch batch{.commandCount = 2};
            batch.commands[0] = Start();
            batch.commands[1] = Stop();
            AudioCommand mixed;
            REQUIRE(MakeScheduledAudioBatchCommand(batch, storage, mixed) == ScheduledAudioCommandBatchStatus::Ok);
            REQUIRE(staging.Submit(Start()).sequence == 1);
            REQUIRE(staging.Submit(Start()).sequence == 2);
            REQUIRE(staging.Submit(mixed).sequence == 3);
            REQUIRE(staging.Submit(Stop()).sequence == 4);

            bool resetting = false;
            SECTION("scene unload is waiting for reserved capacity") {
                REQUIRE(staging.StageSceneUnload(Scene()).status == AudioCommandStagingStatus::CriticalRetry);
            }
            SECTION("epoch reset is waiting for reserved capacity") {
                resetting = true;
                REQUIRE(staging.StageReset().status == AudioCommandStagingStatus::CriticalRetry);
            }
            REQUIRE(staging.Pump(2).published == 2);
            const auto blocked = resetting ? AudioCommandStagingStatus::Closed : AudioCommandStagingStatus::InvalidScene;
            REQUIRE(staging.Submit(mixed).status == blocked);

            auto critical = batch;
            critical.commands[0] = Stop();
            critical.commands[1].payload = AudioReleaseResourceCommand{storage};
            auto releaseStorage = storage;
            releaseStorage.slot = 2;
            AudioCommand release;
            REQUIRE(MakeScheduledAudioBatchCommand(critical, releaseStorage, release) == ScheduledAudioCommandBatchStatus::Ok);
            REQUIRE(staging.Submit(release).sequence == 5);
            const auto barrier = resetting ? staging.StageReset() : staging.StageSceneUnload(Scene());
            REQUIRE(barrier.sequence == 6);
            REQUIRE(staging.Close() == AudioCommandStagingStatus::Ok);
            AudioCommandRecord record;
            for (std::uint64_t sequence = 1; sequence <= 6; ++sequence) {
                static_cast<void>(staging.Pump(1));
                REQUIRE(staging.TryConsume(record));
                REQUIRE(record.sequence == sequence);
            }
            CHECK(staging.IsDrained());
        }

        TEST_CASE("Audio staging close drains accepted records and moves leave inert owners", "[unit][audio][commands]") {
            auto staging = Staging();
            REQUIRE(staging.RegisterScene(Scene()) == AudioCommandStagingStatus::Ok);
            REQUIRE(staging.Submit(Start()).sequence == 1);
            REQUIRE(staging.Close() == AudioCommandStagingStatus::Ok);
            REQUIRE(staging.StageReset().status == AudioCommandStagingStatus::Closed);
            REQUIRE(staging.Submit(Stop()).status == AudioCommandStagingStatus::Closed);
            REQUIRE_FALSE(staging.IsDrained());
            auto moved = std::move(staging);
            AudioCommandRecord output;
            REQUIRE(staging.RegisterScene(Scene()) == AudioCommandStagingStatus::Inactive);
            REQUIRE(staging.Submit(Start()).status == AudioCommandStagingStatus::Inactive);
            REQUIRE(staging.StageSceneUnload(Scene()).status == AudioCommandStagingStatus::Inactive);
            REQUIRE(staging.StageReset().status == AudioCommandStagingStatus::Inactive);
            REQUIRE(staging.AcknowledgeScene(Scene(), 1) == AudioCommandStagingStatus::Inactive);
            REQUIRE(staging.Pump(1).status == AudioCommandStagingStatus::Inactive);
            REQUIRE(staging.Close() == AudioCommandStagingStatus::Inactive);
            REQUIRE_FALSE(staging.TryConsume(output));
            REQUIRE(staging.IsDrained());
            REQUIRE(moved.Pump(0).published == 0);
            REQUIRE(moved.Pump(1).published == 1);
            REQUIRE(moved.TryConsume(output));
            REQUIRE(output.sequence == 1);
            REQUIRE(moved.IsDrained());
            staging = std::move(moved);
            REQUIRE(moved.IsDrained());
            REQUIRE(staging.IsDrained());
        }

        TEST_CASE("Audio staging admission pump and callback paths allocate and free no heap", "[unit][audio][commands]") {
            auto staging = Staging();
            const auto scene = Scene();
            const auto start = Start();
            AudioCommandRecord output;
            const auto allocated = Test::allocationCount;
            const auto freed = Test::deallocationCount;
            const auto registered = staging.RegisterScene(scene);
            const auto accepted = staging.Submit(start);
            const auto unload = staging.StageSceneUnload(scene);
            const auto pumped = staging.Pump(4);
            const auto first = staging.TryConsume(output);
            const auto second = staging.TryConsume(output);
            const auto acknowledged = staging.AcknowledgeScene(scene, output.sequence);
            const auto closed = staging.Close();
            const auto drained = staging.IsDrained();
            const auto allocationDelta = Test::allocationCount - allocated;
            const auto freeDelta = Test::deallocationCount - freed;
            REQUIRE(allocationDelta == 0);
            REQUIRE(freeDelta == 0);
            REQUIRE(registered == AudioCommandStagingStatus::Ok);
            REQUIRE(accepted.sequence == 1);
            REQUIRE(unload.sequence == 2);
            REQUIRE(pumped.published == 2);
            REQUIRE(first);
            REQUIRE(second);
            REQUIRE(acknowledged == AudioCommandStagingStatus::Ok);
            REQUIRE(closed == AudioCommandStagingStatus::Ok);
            REQUIRE(drained);
        }

        TEST_CASE("Audio staging transfers four concurrent producers through control to callback", "[unit][audio][commands]") {
            auto staging = Staging();
            REQUIRE(staging.RegisterScene(Scene()) == AudioCommandStagingStatus::Ok);
            ConcurrentRun run{.staging = staging};
            run.Run();
            std::ranges::for_each(std::views::iota(std::size_t{0}, ConcurrentRun::ProducerCount), [&](const std::size_t producer) {
                REQUIRE(run.failures[producer] == AudioCommandStagingStatus::Ok);
                REQUIRE(run.sent[producer] == ConcurrentRun::PerProducer);
                REQUIRE(run.received[producer] == ConcurrentRun::PerProducer);
            });
            REQUIRE(run.closed);
            REQUIRE_FALSE(run.incorrect);
            REQUIRE(run.callbackAllocations == 0);
            REQUIRE(run.callbackFrees == 0);
        }
    }  // namespace
}  // namespace Horo::Audio
