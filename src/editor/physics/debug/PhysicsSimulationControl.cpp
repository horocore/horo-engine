#include "PhysicsSimulationControl.h"

#include "Horo/Physics/PhysicsErrors.h"

#include <limits>
#include <utility>

namespace Horo::Editor {
    namespace {
        using Mode = PhysicsSimulationMode;

        /** @brief Reserve both the departure and the return to Paused so even the final step can complete or cancel. */
        constexpr bool CanLeavePause(std::uint64_t revision) noexcept {
            return revision <= std::numeric_limits<std::uint64_t>::max() - 2;
        }

        static_assert(CanLeavePause(std::numeric_limits<std::uint64_t>::max() - 2));
        static_assert(!CanLeavePause(std::numeric_limits<std::uint64_t>::max() - 1));
        static_assert(!CanLeavePause(std::numeric_limits<std::uint64_t>::max()));

        /** @brief Close owner admission through callbacks and restore it even if error construction throws. */
        struct FixedScope final {
            bool &advancing;

            explicit FixedScope(bool &flag) noexcept : advancing(flag) {
                advancing = true;
            }

            ~FixedScope() {
                advancing = false;
            }
        };
    }  // namespace

    /** @copydoc PhysicsSimulationControl::PhysicsSimulationControl */
    PhysicsSimulationControl::PhysicsSimulationControl(Physics::PhysicsRuntime &runtime,
                                                       Physics::PhysicsSceneActivationSettings settings) noexcept
        : runtime_(runtime), session_(runtime, std::move(settings)) {}

    /** @copydoc PhysicsSimulationControl::CheckOwner */
    Result<void> PhysicsSimulationControl::CheckOwner() const {
        if (std::this_thread::get_id() != owner_)
            return Result<void>::Failure(MakeError(Physics::PhysicsErrors::ThreadAffinityViolation));
        if (advancing_)
            return Result<void>::Failure(MakeError(Physics::PhysicsErrors::InvalidState, "Wait for the current Physics tick to finish."));
        return Result<void>::Success();
    }

    /** @copydoc PhysicsSimulationControl::Read */
    Result<PhysicsSimulationStatus> PhysicsSimulationControl::Read() const {
        using ResultType = Result<PhysicsSimulationStatus>;
        if (auto owner = CheckOwner(); owner.HasError())
            return ResultType::Failure(owner.ErrorValue());
        if (runtime_.State() != Physics::PhysicsRuntimeState::Ready)
            return ResultType::Failure(MakeError(Physics::PhysicsErrors::InvalidState));
        auto tick = session_.PublishedTick();
        if (tick.HasError())
            return ResultType::Failure(tick.ErrorValue());
        return ResultType::Success({session_.WorldIdentity(), tick.Value().completedTick, mode_, modeRevision_});
    }

    /** @copydoc PhysicsSimulationControl::Validate */
    Result<void> PhysicsSimulationControl::Validate(PhysicsSimulationStatus expected) const {
        auto actual = Read();
        if (actual.HasError())
            return Result<void>::Failure(actual.ErrorValue());
        if (actual.Value() != expected)
            return Result<void>::Failure(MakeError(Physics::PhysicsErrors::QuerySnapshotStale, "Refresh Physics simulation status."));
        return Result<void>::Success();
    }

    /** @copydoc PhysicsSimulationControl::Request */
    Result<void> PhysicsSimulationControl::Request(PhysicsSimulationStatus expected, PhysicsSimulationCommand command) {
        if (auto valid = Validate(expected); valid.HasError())
            return valid;
        switch (command) {
            case PhysicsSimulationCommand::Pause:
                if (mode_ != Mode::Paused) {
                    ++modeRevision_;
                    mode_ = Mode::Paused;
                }
                return Result<void>::Success();
            case PhysicsSimulationCommand::Step:
            case PhysicsSimulationCommand::Resume:
                if (mode_ != Mode::Paused)
                    return Result<void>::Failure(
                        MakeError(Physics::PhysicsErrors::InvalidState, "Pause Physics before stepping or resuming."));
                if (!CanLeavePause(modeRevision_))
                    return Result<void>::Failure(
                        MakeError(Physics::PhysicsErrors::GenerationExhausted, "Reset or rebuild the Physics preview."));
                ++modeRevision_;
                mode_ = command == PhysicsSimulationCommand::Step ? Mode::StepPending : Mode::Running;
                return Result<void>::Success();
        }
        return Result<void>::Failure(MakeError(Physics::PhysicsErrors::OperationUnsupported));
    }

    /** @copydoc PhysicsSimulationControl::Advance */
    Result<bool> PhysicsSimulationControl::Advance(Physics::PhysicsWorldId expectedWorld, const Physics::PhysicsFixedTickInput &input) {
        const auto status = Read();
        if (status.HasError())
            return Result<bool>::Failure(status.ErrorValue());
        if (status.Value().world != expectedWorld)
            return Result<bool>::Failure(MakeError(Physics::PhysicsErrors::HandleWorldMismatch));
        if (mode_ == Mode::Paused)
            return Result<bool>::Success(false);
        FixedScope scope{advancing_};
        if (auto tick = session_.AdvanceFixedTick(input); tick.HasError())
            return Result<bool>::Failure(tick.ErrorValue());
        if (mode_ == Mode::StepPending) {
            ++modeRevision_;
            mode_ = Mode::Paused;
        }
        return Result<bool>::Success(true);
    }

    /** @copydoc PhysicsSimulationControl::Publish */
    Result<void> PhysicsSimulationControl::Publish(Runtime::RuntimePhase phase, const Runtime::RuntimeSceneDefinition &definition,
                                                   const Runtime::RuntimeSceneView &source) {
        if (phase != Runtime::RuntimePhase::CommitDeferredLifecycleChanges)
            return Result<void>::Failure(MakeError(Physics::PhysicsErrors::InvalidState, "Publish Physics only at the lifecycle barrier."));
        if (auto staged = session_.Prepare(definition, source); staged.HasError())
            return staged;
        if (auto published = session_.Commit(phase, source); published.HasError())
            return published;
        source_ = source.Identity();
        assets_ = source.AssetRegistryRevision();
        structuralRevision_ = source.StructuralRevision();
        modeRevision_ = 1;
        mode_ = Mode::Paused;
        return Result<void>::Success();
    }

    /** @copydoc PhysicsSimulationControl::Open */
    Result<void> PhysicsSimulationControl::Open(Runtime::RuntimePhase phase, const Runtime::RuntimeSceneDefinition &definition,
                                                const Runtime::RuntimeSceneView &source) {
        if (auto owner = CheckOwner(); owner.HasError())
            return owner;
        if (session_.IsActive() || runtime_.State() != Physics::PhysicsRuntimeState::Ready)
            return Result<void>::Failure(MakeError(Physics::PhysicsErrors::InvalidState));
        if (runtime_.Mode() == Physics::PhysicsRuntimeMode::Null)
            return Result<void>::Failure(MakeError(Physics::PhysicsErrors::CapabilityUnavailable));
        return Publish(phase, definition, source);
    }

    /** @copydoc PhysicsSimulationControl::Replace */
    Result<void> PhysicsSimulationControl::Replace(PhysicsSimulationStatus expected, PhysicsSimulationReplacement replacement,
                                                   Runtime::RuntimePhase phase, const Runtime::RuntimeSceneDefinition &definition,
                                                   const Runtime::RuntimeSceneView &source) {
        if (auto valid = Validate(expected); valid.HasError())
            return valid;
        if (mode_ != Mode::Paused)
            return Result<void>::Failure(MakeError(Physics::PhysicsErrors::InvalidState, "Pause Physics before replacing the world."));
        switch (replacement) {
            case PhysicsSimulationReplacement::Reset:
                if (!source.IsCurrent() || !source.SameIncarnation(source_) || source.StructuralRevision() != structuralRevision_ ||
                    source.AssetRegistryRevision() != assets_)
                    return Result<void>::Failure(MakeError(Physics::PhysicsErrors::QuerySnapshotStale, "Rebuild from the changed scene."));
                break;
            case PhysicsSimulationReplacement::Rebuild:
                break;
            default:
                return Result<void>::Failure(MakeError(Physics::PhysicsErrors::OperationUnsupported));
        }
        return Publish(phase, definition, source);
    }

    /** @copydoc PhysicsSimulationControl::Stop */
    Result<void> PhysicsSimulationControl::Stop(Runtime::RuntimePhase phase) {
        if (auto owner = CheckOwner(); owner.HasError())
            return owner;
        if (auto stopped = session_.Stop(phase); stopped.HasError())
            return stopped;
        source_ = {};
        assets_ = {};
        structuralRevision_ = 0;
        modeRevision_ = 0;
        mode_ = Mode::Paused;
        return Result<void>::Success();
    }
}  // namespace Horo::Editor
