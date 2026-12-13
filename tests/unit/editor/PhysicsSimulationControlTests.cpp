#include "Horo/Physics/PhysicsErrors.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"
#include "PhysicsSimulationControl.h"

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <optional>
#include <thread>
#include <utility>

namespace Horo::Editor {
    namespace {
        using Command = PhysicsSimulationCommand;
        using Mode = PhysicsSimulationMode;
        using Replacement = PhysicsSimulationReplacement;
        namespace Errors = Physics::PhysicsErrors;
        constexpr auto Barrier = Runtime::RuntimePhase::CommitDeferredLifecycleChanges;
        constexpr auto WrongPhase = Runtime::RuntimePhase::FixedUpdate;

        /** @brief Require a typed admission failure from the Physics boundary. */
        void RequireError(const auto &result, const ErrorCodeDescriptor &error) {
            REQUIRE(result.HasError());
            REQUIRE(result.ErrorValue().code.Value() == error.code.Value());
        }

        /** @brief Isolated, assetless scene with one real authored entity. */
        Runtime::RuntimeSceneDefinition Definition(std::uint64_t revision) {
            Runtime::SceneDefinitionBuilder builder{Runtime::SceneDefinitionId{912}, Runtime::SceneDefinitionRevision{revision}};
            Runtime::RuntimeEntityDefinition entity;
            entity.object = {1};
            builder.Add(std::move(entity));
            auto result = std::move(builder).Build();
            REQUIRE(result.HasValue());
            return std::move(result).Value();
        }

        /** @brief Use bounded public settings and a genuine process runtime for both backends. */
        Physics::PhysicsSceneActivationSettings Settings() {
            Physics::PhysicsWorldSettingsDescriptor settings;
            settings.world.capacity = {16, 32, 16, 4096};
            settings.budgets.maximumContactPairs = 32;
            settings.budgets.maximumContactConstraints = 16;
            settings.budgets.maximumInFlightPairs = 8;
            settings.budgets.scratchBytes = 1024 * 1024;
            return {Physics::PhysicsWorldSettings::Capture(settings).Value(), Character::CharacterWorldSettings::Capture({}).Value(), {}};
        }

#if HORO_TEST_PHYSICS_NATIVE
        /** @brief One host providing its real process runtime, resolved source and fixed update inputs. */
        struct Host final {
            std::unique_ptr<Physics::PhysicsRuntime> runtime =
                Physics::PhysicsRuntime::Create(Physics::PhysicsRuntimeMode::Canonical).Value();
            Runtime::RuntimeSceneDefinition definition = Definition(1);
            std::unique_ptr<Runtime::RuntimeScene> scene = Runtime::RuntimeScene::Create(definition, Runtime::SceneRuntimeId{7}).Value();
            PhysicsSimulationControl control{*runtime, Settings()};

            Host() {
                REQUIRE(control.Open(Barrier, definition, scene->View()).HasValue());
            }

            PhysicsSimulationStatus Status() const {
                auto result = control.Read();
                REQUIRE(result.HasValue());
                return result.Value();
            }

            Physics::PhysicsFixedTickInput Next() const {
                return {.simulationTick = Status().completedTick + 1,
                        .sceneGeneration = scene->View().RuntimeId().value,
                        .fixedDelta = Duration::FromNanoseconds(16'666'667)};
            }
        };
#endif
    }  // namespace

    TEST_CASE("Physics controls reject omitted simulation without claiming a play world", "[editor][physics][controls]") {
        auto runtime = Physics::PhysicsRuntime::Create(Physics::PhysicsRuntimeMode::Null).Value();
        auto definition = Definition(1);
        auto scene = Runtime::RuntimeScene::Create(definition, Runtime::SceneRuntimeId{7}).Value();
        PhysicsSimulationControl control{*runtime, Settings()};
        RequireError(control.Open(Barrier, definition, scene->View()), Errors::CapabilityUnavailable);
        RequireError(control.Read(), Errors::InvalidState);
        RequireError(control.Request({}, Command::Step), Errors::InvalidState);
        REQUIRE(control.Stop(Barrier).HasValue());
        REQUIRE(runtime->State() == Physics::PhysicsRuntimeState::Ready);
    }

#if HORO_TEST_PHYSICS_NATIVE
    TEST_CASE("A Physics step consumes exactly one successful fixed publication", "[editor][physics][controls]") {
        Host host;
        auto &control = host.control;
        const auto initial = host.Status();
        REQUIRE(initial.mode == Mode::Paused);
        REQUIRE(initial.completedTick == 0);
        REQUIRE_FALSE(control.Advance(host.Status().world, host.Next()).Value());
        RequireError(control.Request(initial, static_cast<Command>(255)), Errors::OperationUnsupported);
        REQUIRE(control.Request(initial, Command::Step).HasValue());
        RequireError(control.Request(initial, Command::Step), Errors::QuerySnapshotStale);
        RequireError(control.Request(host.Status(), Command::Step), Errors::InvalidState);
        auto invalid = host.Next();
        invalid.fixedDelta = Duration::FromNanoseconds(1);
        RequireError(control.Advance(host.Status().world, invalid), Errors::DescriptorInvalid);
        REQUIRE(host.Status().mode == Mode::StepPending);
        REQUIRE(host.Status().completedTick == 0);
        REQUIRE(control.Advance(host.Status().world, host.Next()).Value());
        REQUIRE(host.Status().mode == Mode::Paused);
        REQUIRE_FALSE(control.Advance(host.Status().world, host.Next()).Value());
        REQUIRE(host.Status().completedTick == 1);
        REQUIRE(host.Status().modeRevision == initial.modeRevision + 2);
        RequireError(control.Request(initial, Command::Resume), Errors::QuerySnapshotStale);
        REQUIRE(control.Request(host.Status(), Command::Resume).HasValue());
        REQUIRE(control.Advance(host.Status().world, host.Next()).Value());
        REQUIRE(control.Advance(host.Status().world, host.Next()).Value());
        REQUIRE(control.Request(host.Status(), Command::Pause).HasValue());
        REQUIRE(control.Request(host.Status(), Command::Step).HasValue());
        REQUIRE(control.Request(host.Status(), Command::Pause).HasValue());
        REQUIRE_FALSE(control.Advance(host.Status().world, host.Next()).Value());
        REQUIRE(host.Status().completedTick == 3);
    }

    TEST_CASE("Physics controls reject replay after a mode cycle without a fixed tick", "[editor][physics][controls]") {
        Host host;
        auto &control = host.control;
        for (const Command command : {Command::Step, Command::Resume}) {
            const auto before = host.Status();
            REQUIRE(control.Request(before, command).HasValue());
            const auto active = host.Status();
            REQUIRE(control.Request(active, Command::Pause).HasValue());
            const auto paused = host.Status();
            REQUIRE(paused.world == before.world);
            REQUIRE(paused.completedTick == before.completedTick);
            REQUIRE(paused.mode == before.mode);
            REQUIRE(active.modeRevision == before.modeRevision + 1);
            REQUIRE(paused.modeRevision == active.modeRevision + 1);
            RequireError(control.Request(before, command), Errors::QuerySnapshotStale);
            RequireError(control.Replace(before, Replacement::Reset, Barrier, host.definition, host.scene->View()),
                         Errors::QuerySnapshotStale);
            REQUIRE(host.Status() == paused);
            REQUIRE(control.Request(paused, command).HasValue());
            RequireError(control.Request(active, Command::Pause), Errors::QuerySnapshotStale);
            REQUIRE(control.Request(host.Status(), Command::Pause).HasValue());
        }
    }

    TEST_CASE("Physics reset and rebuild preserve the old world until validated publication", "[editor][physics][controls]") {
        Host host;
        auto &control = host.control;
        REQUIRE(control.Request(host.Status(), Command::Step).HasValue());
        RequireError(control.Replace(host.Status(), Replacement::Reset, Barrier, host.definition, host.scene->View()),
                     Errors::InvalidState);
        REQUIRE(control.Advance(host.Status().world, host.Next()).Value());
        const auto first = host.Status();
        auto impostor = Runtime::RuntimeScene::Create(host.definition, Runtime::SceneRuntimeId{7}).Value();
        RequireError(control.Replace(first, Replacement::Reset, Barrier, host.definition, impostor->View()), Errors::QuerySnapshotStale);
        RequireError(control.Replace(first, Replacement::Reset, WrongPhase, host.definition, host.scene->View()), Errors::InvalidState);
        REQUIRE(host.Status() == first);
        REQUIRE(control.Replace(first, Replacement::Reset, Barrier, host.definition, host.scene->View()).HasValue());
        const auto reset = host.Status();
        REQUIRE(reset.completedTick == 0);
        REQUIRE(reset.mode == Mode::Paused);
        REQUIRE(reset.modeRevision == 1);
        REQUIRE(reset.world != first.world);
        REQUIRE(control.Request(reset, Command::Step).HasValue());
        RequireError(control.Advance(first.world, host.Next()), Errors::HandleWorldMismatch);
        REQUIRE(host.Status().mode == Mode::StepPending);
        REQUIRE(control.Request(host.Status(), Command::Pause).HasValue());

        const auto cancelled = host.Status();
        auto replacement = Definition(2);
        auto scene = Runtime::RuntimeScene::Create(replacement, Runtime::SceneRuntimeId{8}).Value();
        RequireError(control.Replace(cancelled, Replacement::Rebuild, Barrier, replacement, host.scene->View()),
                     Errors::QuerySnapshotStale);
        REQUIRE(host.Status() == cancelled);
        REQUIRE(control.Replace(cancelled, Replacement::Rebuild, Barrier, replacement, scene->View()).HasValue());
        REQUIRE(host.Status().world != reset.world);
        RequireError(control.Request(cancelled, Command::Step), Errors::QuerySnapshotStale);
        REQUIRE(control.Request(host.Status(), Command::Step).HasValue());
        auto tick = host.Next();
        RequireError(control.Advance(host.Status().world, tick), Errors::QuerySnapshotStale);
        tick.sceneGeneration = 8;
        REQUIRE(control.Advance(host.Status().world, tick).Value());
        REQUIRE(host.Status().completedTick == 1);
    }

    TEST_CASE("Physics controls fence worker, callback and shutdown admission", "[editor][physics][controls]") {
        Host host;
        auto &control = host.control;
        const auto initial = host.Status();
        std::optional<Result<void>> foreign;
        std::thread worker([&] {
            foreign = control.Request(initial, Command::Resume);
        });
        worker.join();
        REQUIRE(foreign);
        RequireError(*foreign, Errors::ThreadAffinityViolation);
        REQUIRE(host.Status() == initial);
        REQUIRE(control.Request(initial, Command::Step).HasValue());

        struct Probe final {
            PhysicsSimulationControl &control;
            PhysicsSimulationStatus pending;
            std::optional<Result<void>> pause;
            std::optional<Result<void>> stop;
        } probe{control, host.Status(), {}, {}};

        auto tick = host.Next();
        tick.observer = {&probe, [](void *context, Physics::PhysicsTickPhase phase, std::uint64_t) noexcept {
            if (phase != Physics::PhysicsTickPhase::ApplyDeferredPreStep)
                return;
            auto &state = *static_cast<Probe *>(context);
            state.pause = state.control.Request(state.pending, Command::Pause);
            state.stop = state.control.Stop(Barrier);
        }};
        REQUIRE(control.Advance(host.Status().world, tick).Value());
        REQUIRE(probe.pause);
        REQUIRE(probe.stop);
        RequireError(*probe.pause, Errors::InvalidState);
        RequireError(*probe.stop, Errors::InvalidState);
        RequireError(control.Stop(WrongPhase), Errors::InvalidState);
        const auto final = host.Status();
        REQUIRE(final.completedTick == 1);
        host.runtime->Shutdown();
        RequireError(control.Request(final, Command::Resume), Errors::InvalidState);
        RequireError(control.Advance(final.world, tick), Errors::InvalidState);
        REQUIRE(control.Stop(Barrier).HasValue());
        REQUIRE(control.Stop(Barrier).HasValue());
        RequireError(control.Open(Barrier, host.definition, host.scene->View()), Errors::InvalidState);
    }
#endif
}  // namespace Horo::Editor
