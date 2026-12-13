#pragma once

/** @file PhysicsSimulationControl.h @brief Owner-thread commands for an isolated editor Physics simulation. */

#include "Horo/Physics/PhysicsSceneActivation.h"
#include "Horo/Runtime/FrameScheduler.h"

#include <cstdint>
#include <thread>

namespace Horo::Editor {
    /** @brief StepPending reserves the next successful fixed update and then returns to Paused. */
    enum class PhysicsSimulationMode : std::uint8_t {
        Paused,
        Running,
        StepPending
    };

    /** @brief Pause also cancels a pending, unstarted single step. */
    enum class PhysicsSimulationCommand : std::uint8_t {
        Pause,
        Resume,
        Step
    };

    /** @brief Reset requires the original source. Rebuild admits a new resolved source. */
    enum class PhysicsSimulationReplacement : std::uint8_t {
        Reset,
        Rebuild
    };

    /** @brief Copied evidence required when applying a UI command. No owner, callbacks or resource leases escape. */
    struct PhysicsSimulationStatus final {
        Physics::PhysicsWorldId world;
        std::uint64_t completedTick{};
        PhysicsSimulationMode mode{PhysicsSimulationMode::Paused};
        std::uint64_t modeRevision{}; /**< Advances on each mode transition, including cancellation before the next tick. */
        [[nodiscard]] bool operator==(const PhysicsSimulationStatus &) const noexcept = default;
    };

    /**
     * @brief Host-owned gate over an isolated Physics play world. UI code only submits intent and copied evidence.
     * @pre Construct, drive and destroy on the Physics owner thread. The process runtime and worker pool
     * outlive this object. Destruction requires joined fixed work. No document, scene or tick input is retained.
     * @details The host supplies real lifecycle phases and fixed inputs. This preview does not drive gameplay,
     * Character updates, scene writeback, process shutdown or any worker lifetime.
     */
    class PhysicsSimulationControl final {
    public:
        /** @brief Borrow the owner runtime and capture immutable settings without opening a world. */
        PhysicsSimulationControl(Physics::PhysicsRuntime &runtime, Physics::PhysicsSceneActivationSettings settings) noexcept;

        /** @brief Open a paused preview at the lifecycle barrier from a matching definition and view borrowed for this call. */
        [[nodiscard]] Result<void> Open(Runtime::RuntimePhase phase, const Runtime::RuntimeSceneDefinition &definition,
                                        const Runtime::RuntimeSceneView &source);
        /** @brief Copy the active world's actual publication evidence between ticks. */
        [[nodiscard]] Result<PhysicsSimulationStatus> Read() const;
        /** @brief Apply one command between fixed updates against the observed world, completed tick, mode and mode revision. */
        [[nodiscard]] Result<void> Request(PhysicsSimulationStatus expected, PhysicsSimulationCommand command);
        /** @brief Stage and commit a fresh paused world at the lifecycle barrier. Both inputs are borrowed only for this call.
         * @return Typed failure preserving the prior world, or success with a new generation at tick zero. */
        [[nodiscard]] Result<void> Replace(PhysicsSimulationStatus expected, PhysicsSimulationReplacement replacement,
                                           Runtime::RuntimePhase phase, const Runtime::RuntimeSceneDefinition &definition,
                                           const Runtime::RuntimeSceneView &source);
        /** @brief Offer the next local fixed tick with the host's exact quantum, generation and synchronous work.
         * @param expectedWorld Generation for which this input was prepared. @param input Borrowed for this call only.
         * @return False when paused, true after joined publication, or a typed error retaining pending step intent. */
        [[nodiscard]] Result<bool> Advance(Physics::PhysicsWorldId expectedWorld, const Physics::PhysicsFixedTickInput &input);
        /** @brief Retire the preview at the lifecycle barrier, including after process shutdown. Idempotent. */
        [[nodiscard]] Result<void> Stop(Runtime::RuntimePhase phase);

    private:
        /** @brief Reject foreign or nested entry before observing mutable simulation state. */
        [[nodiscard]] Result<void> CheckOwner() const;
        /** @brief Reject stale copied commands before changing admission or staging a world. */
        [[nodiscard]] Result<void> Validate(PhysicsSimulationStatus expected) const;
        /** @brief Publish only through the session's aggregate transaction at the host barrier. */
        [[nodiscard]] Result<void> Publish(Runtime::RuntimePhase phase, const Runtime::RuntimeSceneDefinition &definition,
                                           const Runtime::RuntimeSceneView &source);

        const std::thread::id owner_{std::this_thread::get_id()};
        Physics::PhysicsRuntime &runtime_;
        Physics::PhysicsPlayWorldSession session_;
        Runtime::RuntimeSceneView::IncarnationIdentity source_;
        Assets::AssetRegistryRevision assets_{};
        std::uint64_t structuralRevision_{};
        PhysicsSimulationMode mode_{PhysicsSimulationMode::Paused};
        std::uint64_t modeRevision_{};
        bool advancing_{};
    };
}  // namespace Horo::Editor
