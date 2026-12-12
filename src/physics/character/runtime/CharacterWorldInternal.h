#pragma once

#include "../../internal/CharacterSceneFixedAccess.h"
#include "../controller/CharacterCapabilityInternal.h"
#include "../controller/CharacterControllerRegistry.h"
#include "../controller/CharacterFastPathStorage.h"
#include "../diagnostics/CharacterDebugStorageInternal.h"
#include "Horo/Physics/CharacterWorld.h"
#include "Horo/Physics/PhysicsWorldSettings.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <limits>
#include <mutex>
#include <new>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace Horo::Character {
    namespace Detail {
        /** @brief Owner-lane identity and count retained between staging and the scheduler fence. */
        struct StagedCharacterSceneTick final {
            CharacterSceneTickAttempt attempt;
            std::uint32_t applied{};
            std::optional<CharacterTransformPublication> teleport;
            CancellationToken teleportLifetime;
            Duration delta;
            bool hasPlatformTargets{};
        };

        /** @brief Target-private owned controller state prepared for later fixed-tick behavior. */
        struct CharacterControllerRecord final {
            CharacterControllerDescriptor descriptor;
            std::optional<CharacterMovementRequest> lastMovement;
            CharacterTransformPublication publication;
            std::optional<CharacterLocomotionSnapshot> locomotion;
            std::uint64_t lastSequence{};
            std::uint64_t stateRevision{};
            std::uint64_t lastTeleportTick{};
            std::optional<std::uint64_t> reservedTeleportTick;
            bool spawned{};
            Physics::PhysicsCapsuleShape capsule;
            CharacterStance stance{CharacterStance::Standing};
            CharacterRootMotionSource lastRootMotion;
        };

        /** @brief Process-owned synchronization and non-wrapping Character world identity source. */
        struct CharacterWorldIdentityAuthority final {
            std::mutex mutex;
            std::uint64_t next{1};
        };

        /** @brief Encapsulates command and publication mutex ownership for one Character world. */
        class CharacterWorldSynchronization final {
        public:
            [[nodiscard]] std::unique_lock<std::mutex> TryLockCommands() {
                return std::unique_lock{commandMutex_, std::try_to_lock};
            }

            [[nodiscard]] std::scoped_lock<std::mutex> LockCommands() const {
                return std::scoped_lock{commandMutex_};
            }

            [[nodiscard]] std::scoped_lock<std::mutex> LockPublication() const {
                return std::scoped_lock{publicationMutex_};
            }

            /** @brief Producer admission never waits behind owner mutation or a concurrent copied-state reader. */
            [[nodiscard]] std::unique_lock<std::mutex> TryLockRegistry() const {
                return std::unique_lock{registryMutex_, std::try_to_lock};
            }

            [[nodiscard]] std::scoped_lock<std::mutex> LockRegistry() const {
                return std::scoped_lock{registryMutex_};
            }

        private:
            mutable std::mutex commandMutex_;
            mutable std::mutex publicationMutex_;
            mutable std::mutex registryMutex_;
        };

        [[nodiscard]] inline CharacterWorldIdentityAuthority &WorldIdentityAuthority() {
            static CharacterWorldIdentityAuthority authority;
            return authority;
        }

        [[nodiscard]] inline Result<CharacterWorldDescriptor> CompleteWorldDescriptor(
            const CharacterWorldPreparationDescriptor &descriptor) {
            if (const std::array valid{descriptor.sceneGeneration != 0, descriptor.physicsWorld.IsValid(),
                                       descriptor.collisionFilterGeneration != 0, descriptor.originGeneration != 0,
                                       descriptor.physicsSnapshotRevision != 0};
                !std::ranges::all_of(valid, std::identity{})) {
                return Result<CharacterWorldDescriptor>::Failure(MakeError(CharacterErrors::WorldInvalid));
            }
            CharacterWorldIdentityAuthority &authority = WorldIdentityAuthority();
            const std::lock_guard identityLock{authority.mutex};
            if (authority.next == std::numeric_limits<std::uint64_t>::max())
                return Result<CharacterWorldDescriptor>::Failure(MakeError(CharacterErrors::GenerationExhausted));
            const std::uint64_t identityValue = authority.next++;
            const auto identity = CharacterWorldId::Create(identityValue);
            if (identity.HasError())
                return Result<CharacterWorldDescriptor>::Failure(identity.ErrorValue());
            return Result<CharacterWorldDescriptor>::Success({descriptor.sceneGeneration, identity.Value(), descriptor.physicsWorld,
                                                              descriptor.collisionFilterGeneration, descriptor.originGeneration,
                                                              descriptor.physicsSnapshotRevision});
        }

        [[nodiscard]] inline Result<void> RequireOwnerThread(const std::thread::id ownerThread) {
            if (ownerThread != std::this_thread::get_id())
                return Result<void>::Failure(
                    MakeError(CharacterErrors::InvalidState, "Character world mutation requires its preparation thread."));
            return Result<void>::Success();
        }

        [[nodiscard]] inline Result<void> RequirePlacementMutation(const auto &impl) {
            if (const auto owner = RequireOwnerThread(impl.ownerThread); owner.HasError())
                return owner;
            if (impl.state.load() == CharacterWorldState::Destroyed || impl.ticking.load() || impl.placementActive)
                return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
            return Result<void>::Success();
        }
    }  // namespace Detail

    struct CharacterWorld::Impl final {  // NOSONAR(cpp:S1820) -- the flat hot-state layout keeps command and lifecycle data contiguous.

        Impl(const CharacterWorldDescriptor &owner, const CharacterWorldSettings &worldSettings,
             Detail::CharacterControllerRegistry<Detail::CharacterControllerRecord> &&controllerRegistry,
             Physics::PhysicsSurfaceWorldBinding surfaceBinding)
            : descriptor(owner), settings(worldSettings), surfaces(std::move(surfaceBinding)), controllers(std::move(controllerRegistry)),
              fastPath(settings), controllerGenerations(settings.Values().capacities.maximumControllers),
              closedSequences(settings.Values().capacities.maximumControllers), debug(settings) {}

        CharacterWorldDescriptor descriptor;
        CharacterWorldSettings settings;
        Physics::PhysicsSurfaceWorldBinding surfaces;
        Detail::CharacterControllerRegistry<Detail::CharacterControllerRecord> controllers;
        Detail::CharacterFastPathStorage fastPath;
        std::vector<std::uint32_t> controllerGenerations;
        std::vector<std::uint64_t> closedSequences;
        Detail::CharacterDebugStorage debug;
        Detail::CharacterWorldSynchronization synchronization;
        CharacterPublishedTick published;
        std::atomic<std::uint64_t> closedTick{};
        std::atomic<std::uint64_t> frozenSceneTick{}; /**< Producer admission fence while the staged queue is retained. */
        std::optional<Detail::StagedCharacterSceneTick> stagedSceneTick; /**< Read and resolved only on the owner lane. */
        std::uint64_t lastSceneAttempt{}; /**< Owner-lane watermark includes aborted attempts so they cannot be reopened. */
        std::atomic<bool> acceptingCommands{};
        std::atomic<std::uint64_t> admittedCommands{};
        std::atomic<std::uint64_t> rejectedCommands{};
        std::atomic<std::uint64_t> commandOverflowCount{};
        std::atomic<std::uint64_t> completedTicks{};
        std::atomic<std::uint32_t> pendingCommands{};
        std::atomic<std::uint32_t> maximumCommandDepth{};
        std::thread::id ownerThread{std::this_thread::get_id()};
        std::atomic<CharacterWorldState> state{CharacterWorldState::Prepared};
        std::atomic<bool> ticking{};
        std::uint32_t tickQueries{}; /**< Owner-thread count, reset before each fixed-tick attempt. */
        bool placementActive{};
        bool shutdownRequested{};
        Detail::CharacterCapabilityRegistry capabilities;
        std::vector<std::weak_ptr<const Detail::CharacterCheckpoint>> checkpoints; /**< Owner-lane retained history accounting. */
    };

    namespace Detail {
        /** @brief Reserves one query from the shared shape/movement fixed-tick work bound. */
        [[nodiscard]] Result<void> ReserveTickQuery(auto &impl) {
            if (impl.tickQueries >= impl.settings.Values().work.maximumQueriesPerTick)
                return Result<void>::Failure(MakeError(CharacterErrors::CapacityExceeded));
            ++impl.tickQueries;
            return Result<void>::Success();
        }

        /** @brief Revalidates world liveness after a borrowed query callback while preserving its original typed error. */
        [[nodiscard]] Result<void> ValidateTickQueryContinuation(const auto &impl, const auto &probe) {
            if (impl.state.load() != CharacterWorldState::Active)
                return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
            if (probe.HasError())
                return Result<void>::Failure(probe.ErrorValue());
            return Result<void>::Success();
        }

        /** @brief Drains controller storage after an owner-thread shutdown deferred by a guarded operation. */
        template <typename Impl> void DrainDeferredShutdown(Impl &impl) noexcept {
            if (!impl.shutdownRequested)
                return;
            const auto registryLock = impl.synchronization.LockRegistry();
            impl.controllers.Drain();
            impl.shutdownRequested = false;
        }

        /** @brief Captures the exact Character owner and Physics publication required by one synchronous query. */
        [[nodiscard]] CharacterPhysicsQueryExpectations QueryExpectations(const auto &impl, const std::uint64_t tick) noexcept {
            return {impl.descriptor.sceneGeneration,           impl.descriptor.identity,         impl.descriptor.physicsWorld,
                    impl.descriptor.collisionFilterGeneration, impl.descriptor.originGeneration, tick,
                    impl.descriptor.physicsSnapshotRevision};
        }
    }  // namespace Detail
}  // namespace Horo::Character
