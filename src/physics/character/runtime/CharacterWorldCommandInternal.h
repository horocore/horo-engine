#pragma once
#include "../movement/CharacterWorldMovementInternal.h"
#include "../movement/CharacterWorldShapeInternal.h"
#include "../platform/CharacterWorldPlatformInternal.h"
#include "../query/CharacterSurfaceInternal.h"

namespace Horo::Character::Detail {
    /** @brief Includes a Scene frame that is closed to producers pending the scheduler decision. */
    [[nodiscard]] std::uint64_t ClosedAdmissionTick(const auto &impl) noexcept {
        const auto frozen = impl.frozenSceneTick.load();
        return std::max(frozen, impl.closedTick.load());
    }

    /** @brief Validates immutable request evidence before attempting queue ownership. */
    [[nodiscard]] Result<void> ValidateAdmissionRequest(const auto &impl, const CharacterMovementRequest &request) {
        if (!impl.acceptingCommands.load())
            return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
        if (const auto valid = ValidateCharacterMovementRequest(request, impl.descriptor.sceneGeneration, impl.descriptor.identity);
            valid.HasError())
            return valid;
        if (request.tick <= ClosedAdmissionTick(impl))
            return Result<void>::Failure(MakeError(CharacterErrors::CommandOrderInvalid));
        return Result<void>::Success();
    }

    /** @brief Tests whether one queued sequence makes a new request duplicate or globally stale. */
    [[nodiscard]] bool ConflictsWithQueuedCommand(const CharacterMovementRequest &queued,
                                                  const CharacterMovementRequest &request) noexcept {
        if (queued.controller != request.controller)
            return false;
        if (queued.rootMotion.has_value() && request.rootMotion.has_value() && queued.tick != request.tick) {
            const auto &earlier = queued.tick < request.tick ? queued.rootMotion->source : request.rootMotion->source;
            const auto &later = queued.tick < request.tick ? request.rootMotion->source : queued.rootMotion->source;
            if (earlier.simulationTick >= later.simulationTick || earlier.attempt >= later.attempt)
                return true;
        }
        return (queued.tick == request.tick && queued.sequence == request.sequence) ||
               (queued.tick < request.tick && queued.sequence >= request.sequence) ||
               (queued.tick > request.tick && queued.sequence <= request.sequence);
    }

    /** @brief Revalidates owner lifecycle, slot routing, sequence and filter identity under admission locks. */
    [[nodiscard]] Result<void> ValidateLockedCommandRouting(const auto &impl, const CharacterMovementRequest &request) {
        if (!impl.acceptingCommands.load())
            return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
        const std::uint32_t slot = request.controller.slot.index;
        if (slot >= impl.controllerGenerations.size() || impl.controllerGenerations[slot] != request.controller.slot.generation)
            return Result<void>::Failure(MakeError(CharacterErrors::HandleStale));
        if (request.tick <= ClosedAdmissionTick(impl) || request.sequence <= impl.closedSequences[slot])
            return Result<void>::Failure(MakeError(CharacterErrors::CommandOrderInvalid));
        if (request.filterChange) {
            if (const auto valid = ValidateCharacterCollisionSelectors(*request.filterChange, impl.descriptor.physicsWorld);
                valid.HasError())
                return valid;
        }
        return Result<void>::Success();
    }

    /** @brief Requires resident placement state before staging geometry/filter edits or a move competing with teleport. */
    [[nodiscard]] Result<void> ValidateCommandMutationState(const CharacterControllerRecord &record,
                                                            const CharacterMovementRequest &request) {
        if (!record.spawned &&
            (request.shapeChange.has_value() || request.stance != CharacterStanceIntent::Keep || request.filterChange.has_value()))
            return Result<void>::Failure(
                MakeError(CharacterErrors::InvalidState, "Shape and filter changes require a spawned controller."));
        if (!record.spawned && request.rootMotion.has_value())
            return Result<void>::Failure(MakeError(CharacterErrors::InvalidState, "Root motion requires a spawned controller."));
        if (record.reservedTeleportTick == request.tick || record.lastTeleportTick == request.tick)
            return Result<void>::Failure(
                MakeError(CharacterErrors::CommandOrderInvalid, "Move and teleport cannot target one Character tick."));
        if (request.rootMotion.has_value() && (request.rootMotion->source.simulationTick <= record.lastRootMotion.simulationTick ||
                                               request.rootMotion->source.attempt <= record.lastRootMotion.attempt))
            return Result<void>::Failure(MakeError(CharacterErrors::CommandOrderInvalid, "Root motion source has already been committed."));
        return Result<void>::Success();
    }

    /** @brief Preserves admission error precedence while checking resident state and nonrevoked queue conflicts. */
    [[nodiscard]] Result<void> ValidateLockedAdmission(const auto &impl, const CharacterMovementRequest &request) {
        if (const auto routing = ValidateLockedCommandRouting(impl, request); routing.HasError())
            return routing;
        const auto record = impl.controllers.Resolve(request.controller);
        if (record.HasError())
            return Result<void>::Failure(record.ErrorValue());
        if (const auto mutation = ValidateCommandMutationState(*record.Value(), request); mutation.HasError())
            return mutation;
        if (std::ranges::any_of(impl.fastPath.Commands(), [&request](const CharacterQueuedMovement &queued) {
            return !queued.revocation.IsCancellationRequested() && ConflictsWithQueuedCommand(queued.request, request);
        }))
            return Result<void>::Failure(MakeError(CharacterErrors::CommandOrderInvalid));
        return Result<void>::Success();
    }

    /** @brief Orders owned commands independently of producer arrival timing. */
    [[nodiscard]] bool CommandLess(const CharacterMovementRequest &left, const CharacterMovementRequest &right) noexcept {
        if (left.tick != right.tick)
            return left.tick < right.tick;
        if (left.controller != right.controller)
            return left.controller < right.controller;
        return left.sequence < right.sequence;
    }

    /** @brief Orders copied commands without involving their staging provenance. */
    void SortFrozenCommands(auto &commands) noexcept {
        std::ranges::sort(commands, CommandLess, &CharacterFrozenMovement::request);
    }

    /** @brief Releases the attempted tick exclusion and completes deferred owner shutdown. */
    void ReleaseTick(auto &impl) noexcept {
        impl.debug.End();
        impl.frozenSceneTick.store(0);
        impl.ticking.store(false);
        DrainDeferredShutdown(impl);
    }

    /** @brief Holds the non-reentrant tick guard or transfers it to the Scene transaction. */
    template <typename Impl> struct TickGuard final {
        explicit TickGuard(Impl &impl) noexcept : impl_(impl) {
            impl_.ticking.store(true);
        }

        ~TickGuard() noexcept {
            if (!retained_)
                ReleaseTick(impl_);
        }

        TickGuard(const TickGuard &) = delete;
        TickGuard &operator=(const TickGuard &) = delete;

        /** @brief Transfers release of the active tick exclusion to Scene commit or abort. */
        void RetainForScene() noexcept {
            retained_ = true;
        }

    private:
        Impl &impl_;
        bool retained_{};
    };

    /** @brief Identifies the final replacement for one controller in sorted command scratch. */
    [[nodiscard]] bool IsFinalCommand(const auto &commands, const std::size_t index) noexcept {
        return index + 1 == commands.size() || commands[index + 1].request.controller != commands[index].request.controller;
    }

    /** @brief Validates a frozen frame completely before queue or controller publication changes. */
    [[nodiscard]] Result<void> ValidateFrozenCommands(auto &impl) {
        for (std::size_t index = 0; index < impl.fastPath.CommandScratch().size(); ++index) {
            const auto &commands = impl.fastPath.CommandScratch();
            const CharacterMovementRequest &command = commands[index].request;
            if (const auto valid = ValidateCharacterMovementRequest(command, impl.descriptor.sceneGeneration, impl.descriptor.identity);
                valid.HasError())
                return valid;
            const auto record = impl.controllers.ResolveMutable(command.controller);
            if (record.HasError())
                return Result<void>::Failure(record.ErrorValue());
            // A Scene-only root packet can advance the source after a future command was queued.
            if (IsFinalCommand(commands, index)) {
                if (const auto current = ValidateCommandMutationState(*record.Value(), command); current.HasError())
                    return current;
            }
            if (command.sequence <= record.Value()->lastSequence)
                return Result<void>::Failure(MakeError(CharacterErrors::CommandOrderInvalid));
            if (index != 0 && commands[index - 1].request.controller == command.controller &&
                commands[index - 1].request.sequence == command.sequence)
                return Result<void>::Failure(MakeError(CharacterErrors::CommandOrderInvalid));
        }
        return Result<void>::Success();
    }

    /** @brief Retires the frozen frame's queue entries and advances the producer watermark under the queue lock. */
    void CloseCommandFrame(auto &impl, const std::uint64_t tick) noexcept {
        for (const auto &frozen : impl.fastPath.CommandScratch()) {
            if (!frozen.sceneOnly)
                impl.closedSequences[frozen.request.controller.slot.index] = frozen.request.sequence;
        }
        std::erase_if(impl.fastPath.Commands(), [tick](const CharacterQueuedMovement &queued) {
            return queued.request.tick == tick;
        });
        impl.pendingCommands.store(static_cast<std::uint32_t>(impl.fastPath.Commands().size()));
        impl.closedTick.store(tick);
    }

    /** @brief Reclaims cancelled intents under the queue lock without changing a retained Scene frame. */
    void DiscardRevokedCommands(auto &impl) noexcept {
        const auto frozen = impl.frozenSceneTick.load();
        std::erase_if(impl.fastPath.Commands(), [frozen](const CharacterQueuedMovement &queued) {
            return queued.request.tick != frozen && queued.revocation.IsCancellationRequested();
        });
        impl.pendingCommands.store(static_cast<std::uint32_t>(impl.fastPath.Commands().size()));
    }

    /** @brief Requires every sequence in the journal, including commands superseded in the same tick. */
    [[nodiscard]] Result<void> ValidateRecordedCommands(const auto &impl, std::uint64_t tick,
                                                        std::span<const CharacterMovementRequest> commands) {
        const CharacterMovementRequest *prior{};
        for (const auto &command : commands) {
            if (command.tick != tick)
                return Result<void>::Failure(MakeError(CharacterErrors::CommandOrderInvalid, "Movement belongs to a different tick."));
            if (auto valid = ValidateAdmissionRequest(impl, command); valid.HasError())
                return valid;
            if (auto routed = ValidateLockedCommandRouting(impl, command); routed.HasError())
                return routed;
            const auto record = impl.controllers.Resolve(command.controller);
            if (record.HasError())
                return Result<void>::Failure(record.ErrorValue());
            if (auto state = ValidateCommandMutationState(*record.Value(), command); state.HasError())
                return state;
            const auto previous =
                prior && prior->controller == command.controller ? prior->sequence : impl.closedSequences[command.controller.slot.index];
            if (command.sequence <= previous)
                return Result<void>::Failure(MakeError(CharacterErrors::CommandOrderInvalid, "Duplicate or stale movement sequence."));
            if (command.sequence - previous != 1)
                return Result<void>::Failure(MakeError(CharacterErrors::CommandOrderInvalid, "Missing movement sequence."));
            prior = &command;
        }
        return Result<void>::Success();
    }

    /** @brief Freezes an immutable journal frame without mixing in producer arrivals or discarding live work. */
    [[nodiscard]] Result<void> FreezeRecordedFrame(auto &impl, const CharacterFixedTickInput &input,
                                                   std::span<const CharacterMovementRequest> commands) {
        if (const auto targets = ValidatePlatformTargets(impl, input); targets.HasError())
            return targets;
        const auto queueLock = impl.synchronization.LockCommands();
        if (!impl.fastPath.Commands().empty())
            return Result<void>::Failure(MakeError(CharacterErrors::InvalidState, "Movement replay requires an empty live queue."));
        if (commands.size() > impl.settings.Values().work.maximumCommandsPerTick)
            return Result<void>::Failure(MakeError(CharacterErrors::CapacityExceeded));
        if (auto valid = ValidateRecordedCommands(impl, input.tick, commands); valid.HasError())
            return valid;
        auto &scratch = impl.fastPath.CommandScratch();
        scratch.clear();
        for (const auto &command : commands)
            scratch.push_back({command});
        if (auto valid = ValidateFrozenCommands(impl); valid.HasError())
            return valid;
        // The recorded frame has no live entries against which a future producer could check sequence order.
        // Close all admissions until the ordinary Scene commit or abort releases the fence.
        impl.frozenSceneTick.store(std::numeric_limits<std::uint64_t>::max());
        return Result<void>::Success();
    }

    /** @brief Canonicalizes the eligible frame and freezes it to producers under the queue lock. */
    [[nodiscard]] Result<void> FreezeCommandFrame(auto &impl, const CharacterFixedTickInput &input, const bool retainForScene = false) {
        if (const auto targets = ValidatePlatformTargets(impl, input); targets.HasError())
            return targets;
        const auto queueLock = impl.synchronization.LockCommands();
        DiscardRevokedCommands(impl);
        if (std::ranges::any_of(impl.fastPath.Commands(), [&input](const CharacterQueuedMovement &queued) {
            return queued.request.tick < input.tick;
        }))
            return Result<void>::Failure(MakeError(CharacterErrors::CommandOrderInvalid));
        if (const auto eligible = static_cast<std::size_t>(std::ranges::count_if(impl.fastPath.Commands(),
                                                                                 [&input](const CharacterQueuedMovement &queued) {
            return queued.request.tick == input.tick;
        }));
            eligible > impl.settings.Values().work.maximumCommandsPerTick)
            return Result<void>::Failure(MakeError(CharacterErrors::CapacityExceeded));

        impl.fastPath.CommandScratch().clear();
        for (const CharacterQueuedMovement &queued : impl.fastPath.Commands()) {
            if (queued.request.tick == input.tick)
                impl.fastPath.CommandScratch().push_back({queued.request});
        }
        SortFrozenCommands(impl.fastPath.CommandScratch());
        if (const auto valid = ValidateFrozenCommands(impl); valid.HasError())
            return valid;
        if (retainForScene)
            impl.frozenSceneTick.store(input.tick);
        else
            CloseCommandFrame(impl, input.tick);
        return Result<void>::Success();
    }

    /** @brief Merges validated Animation intent with the last gameplay command or makes a bounded root-only command. */
    [[nodiscard]] Result<void> MergeSceneRootMotion(auto &impl, const CharacterSceneRootMotion &root, std::size_t queued,
                                                    std::uint64_t tick) {
        const auto record = impl.controllers.Resolve(root.controller);
        if (record.HasError())
            return Result<void>::Failure(record.ErrorValue());

        auto &commands = impl.fastPath.CommandScratch();
        const auto gameplay = std::span{commands}.first(queued);
        const auto after = std::ranges::upper_bound(gameplay, root.controller, {}, [](const auto &frozen) {
            return frozen.request.controller;
        });
        auto *selected =
            after != gameplay.begin() && std::prev(after)->request.controller == root.controller ? &*std::prev(after) : nullptr;
        CharacterMovementRequest request =
            selected ? selected->request
                     : CharacterMovementRequest{.controller = root.controller,
                                                .tick = tick,
                                                .sequence = std::max(std::uint64_t{1}, record.Value()->lastSequence)};
        if (request.rootMotion)
            return Result<void>::Failure(
                MakeError(CharacterErrors::RequestInvalid, "Two sources provided root motion for one controller."));
        request.rootMotion = root.intent;
        if (const auto valid = ValidateCharacterMovementRequest(request, impl.descriptor.sceneGeneration, impl.descriptor.identity);
            valid.HasError())
            return valid;
        if (const auto admitted = ValidateCommandMutationState(*record.Value(), request); admitted.HasError())
            return admitted;
        if (selected) {
            selected->request.rootMotion = root.intent;
            return Result<void>::Success();
        }
        if (commands.size() >= impl.settings.Values().work.maximumCommandsPerTick)
            return Result<void>::Failure(MakeError(CharacterErrors::CapacityExceeded));
        commands.push_back({request, true});
        return Result<void>::Success();
    }

    /** @brief Admits unique sorted Scene packets before querying any controller. */
    [[nodiscard]] Result<void> ApplySceneRootMotion(auto &impl, const CharacterSceneTickAttempt attempt,
                                                    const std::span<const CharacterSceneRootMotion> roots) {
        if (roots.empty())
            return Result<void>::Success();
        if (roots.size() > impl.settings.Values().capacities.maximumControllers)
            return Result<void>::Failure(MakeError(CharacterErrors::CapacityExceeded));
        const auto registryLock = impl.synchronization.LockRegistry();
        auto &commands = impl.fastPath.CommandScratch();
        const auto queued = commands.size();
        for (std::size_t index{}; index < roots.size(); ++index) {
            const auto &root = roots[index];
            if (root.intent.source.attempt != attempt.attempt || (index != 0 && !(roots[index - 1].controller < root.controller)))
                return Result<void>::Failure(MakeError(CharacterErrors::CommandOrderInvalid));
            if (const auto merged = MergeSceneRootMotion(impl, root, queued, attempt.tick); merged.HasError())
                return merged;
        }
        if (commands.size() != queued)
            SortFrozenCommands(commands);
        return Result<void>::Success();
    }

    /** @brief Checks one post-tick position against the fixed Character movement envelope. */
    [[nodiscard]] Result<void> ValidateMovementPosition(const auto &impl, const Math::Vec3 previous, const Math::Vec3 candidate) {
        if (!Math::IsFinite(candidate) || std::abs(candidate.x) > Physics::MaximumPhysicsLocalHalfExtentMeters ||
            std::abs(candidate.y) > Physics::MaximumPhysicsLocalHalfExtentMeters ||
            std::abs(candidate.z) > Physics::MaximumPhysicsLocalHalfExtentMeters)
            return Result<void>::Failure(
                MakeError(CharacterErrors::PlacementInvalid, "Character movement result is outside the Physics local-origin envelope."));
        const auto squared = static_cast<double>(Math::LengthSquared(candidate - previous));
        if (const auto maximum = static_cast<double>(impl.settings.Values().work.maximumDisplacementMetersPerTick);
            !std::isfinite(squared) || squared > maximum * maximum)
            return Result<void>::Failure(
                MakeError(CharacterErrors::PlacementInvalid, "Character movement result exceeds its fixed-tick displacement bound."));
        return Result<void>::Success();
    }

    /** @brief Validates and owns one completed movement result after its resolver-specific checks. */
    [[nodiscard]] Result<CharacterMovementResult> FinalizeMovementResult(const auto &impl, CharacterMovementResult result,
                                                                         const Math::Vec3 previousPosition) {
        if (const auto valid = ValidateMovementPosition(impl, previousPosition, result.finalPosition); valid.HasError())
            return Result<CharacterMovementResult>::Failure(valid.ErrorValue());
        return Result<CharacterMovementResult>::Success(std::move(result));
    }

    /** @brief Fence semantic evidence and apply explicit policy before the candidate reaches publication validation. */
    [[nodiscard]] Result<CharacterMovementResult> FinalizeResolvedMovement(const auto &impl, CharacterMovementResult movement,
                                                                           const CharacterControllerDescriptor &descriptor,
                                                                           const Math::Vec3 previousPosition) {
        if (const auto semantics = ValidateCharacterMovementSurfaces(impl.surfaces, movement); semantics.HasError())
            return Result<CharacterMovementResult>::Failure(semantics.ErrorValue());
        FinalizeCharacterSurface(impl.surfaces, descriptor, movement);
        return FinalizeMovementResult(impl, std::move(movement), previousPosition);
    }

    /** @brief Produces a deterministic backend-free result when no Physics resolver is attached. */
    [[nodiscard]] Result<CharacterMovementResult> BuildBaselineMovementResult(const auto &impl, const CharacterMovementRequest &command,
                                                                              const CharacterTransformPublication &previous,
                                                                              const CharacterFixedTickInput &input) {
        CharacterMovementResult result;
        result.controller = command.controller;
        result.tick = input.tick;
        result.sequence = command.sequence;
        result.finalPosition = previous.position;
        result.finalHeading = previous.heading;
        result.achievedVelocityMetersPerSecond = {};
        result.up = previous.up;
        ClearGroundEvidence(result, previous.up);
        if (command.rootMotion.has_value()) {
            const auto root = PlanRootMotion(command, previous);
            const auto admitted =
                AdmitSweepMotion(command, previous, input, {}, impl.settings.Values().work.maximumDisplacementMetersPerTick, root);
            if (admitted.HasError())
                return Result<CharacterMovementResult>::Failure(admitted.ErrorValue());
            result.finalPosition += admitted.Value().remaining;
            result.achievedVelocityMetersPerSecond = admitted.Value().remaining / admitted.Value().elapsedSeconds;
            result.finalHeading = (root.basis * root.twist).Normalized();
            if (const auto feedback = FinishRootMotion(result, command, root, root.worldTravel); feedback.HasError())
                return Result<CharacterMovementResult>::Failure(feedback.ErrorValue());
            return FinalizeMovementResult(impl, std::move(result), previous.position);
        }
        if (command.desiredVelocityMetersPerSecond.has_value()) {
            const double seconds = static_cast<double>(input.fixedDelta.ToNanoseconds()) / 1'000'000'000.0;
            if (!std::isfinite(seconds) || seconds > static_cast<double>(std::numeric_limits<float>::max()))
                return Result<CharacterMovementResult>::Failure(
                    MakeError(CharacterErrors::PlacementInvalid, "Character fixed-tick delta cannot produce a finite movement result."));
            const auto elapsedSeconds = static_cast<float>(seconds);
            result.achievedVelocityMetersPerSecond = *command.desiredVelocityMetersPerSecond;
            result.finalPosition += result.achievedVelocityMetersPerSecond * elapsedSeconds;
        }
        if (command.desiredHeading.has_value())
            result.finalHeading = *command.desiredHeading;
        return FinalizeMovementResult(impl, std::move(result), previous.position);
    }

    /** @brief Resolves and validates one backend-neutral result without mutating the controller. */
    [[nodiscard]] Result<CharacterMovementResult> ResolveMovementResult(auto &impl, const CharacterMovementRequest &command,
                                                                        const CharacterTransformPublication &previous,
                                                                        const CharacterFixedTickInput &input,
                                                                        const CharacterControllerDescriptor &descriptor,
                                                                        const Math::Vec3 previousGravityVelocity,
                                                                        const CharacterPlatformCarry &carry) {
        Result<CharacterMovementResult> resolved = [&]() -> Result<CharacterMovementResult> {
            if (input.observer.movementResult)
                return input.observer.movementResult(input.observer.context, command, previous);
            if (input.query.sweep)
                return BuildCapsuleSweepMovementResult(impl, command, previous, input, descriptor, previousGravityVelocity, carry);
            return BuildBaselineMovementResult(impl, command, previous, input);
        }();
        if (resolved.HasError())
            return Result<CharacterMovementResult>::Failure(resolved.ErrorValue());
        CharacterMovementResult result = std::move(resolved).Value();
        if (result.controller != command.controller || result.tick != input.tick || result.sequence != command.sequence)
            return Result<CharacterMovementResult>::Failure(
                MakeError(CharacterErrors::RequestInvalid, "Movement result identity does not match its admitted command."));
        if (result.rootMotion.has_value() != command.rootMotion.has_value() ||
            (command.rootMotion.has_value() && result.rootMotion->source != command.rootMotion->source))
            return Result<CharacterMovementResult>::Failure(
                MakeError(CharacterErrors::RequestInvalid, "Root motion feedback source does not match."));
        if (result.up != descriptor.up)
            return Result<CharacterMovementResult>::Failure(
                MakeError(CharacterErrors::PlacementInvalid, "Movement result changed the controller up axis."));
        if (const auto valid = ValidateCharacterMovementResult(result, descriptor); valid.HasError())
            return Result<CharacterMovementResult>::Failure(valid.ErrorValue());
        if (input.observer.movementResult && result.rootMotion && !PreservesRootEndpoint(command.rootMotion->delta, *result.rootMotion))
            return Result<CharacterMovementResult>::Failure(
                MakeError(CharacterErrors::RequestInvalid, "Root feedback does not preserve the requested endpoint."));
        return FinalizeMovementResult(impl, std::move(result), previous.position);
    }

    /** @brief Copied committed movement inputs; no borrow into controller storage escapes its lock. */
    struct CharacterControllerMotionInput final {
        CharacterTransformPublication publication;
        Physics::PhysicsCapsuleShape capsule;
        CharacterStance stance{CharacterStance::Standing};
        Math::Vec3 gravityVelocity{};
        std::optional<CharacterPlatformAttachment> platformAttachment;
    };

    /** @brief Copies the last committed motion and geometry while the caller holds registry ownership. */
    [[nodiscard]] CharacterControllerMotionInput CaptureControllerMotion(const CharacterControllerRecord &record) {
        CharacterControllerMotionInput result{record.publication, record.capsule, record.stance};
        if (record.locomotion) {
            result.gravityVelocity = record.locomotion->movement.gravityVelocityMetersPerSecond;
            result.platformAttachment = record.locomotion->movement.platformAttachment;
        }
        return result;
    }

    /** @brief Owns staged shape clearance and its bottom-preserving root without changing controller storage. */
    struct CharacterShapeMovementCandidate final {
        CharacterTransformPublication publication;
        Physics::PhysicsCapsuleShape capsule;
        std::optional<CharacterShapeChangeResult> change;
        bool geometryChanged{};
    };

    /** @brief Resolves the command's effective collision geometry before the movement and support queries. */
    [[nodiscard]] Result<CharacterShapeMovementCandidate> ResolveMovementShape(auto &impl, const CharacterMovementRequest &command,
                                                                               const CharacterFixedTickInput &input,
                                                                               const CharacterControllerMotionInput &previous,
                                                                               const CharacterControllerDescriptor &descriptor,
                                                                               const Math::Vec3 carryDisplacement) {
        CharacterShapeMovementCandidate candidate{previous.publication, previous.capsule};
        if (!command.shapeChange && command.stance == CharacterStanceIntent::Keep)
            return Result<CharacterShapeMovementCandidate>::Success(candidate);
        auto capturedInput = input;
        capturedInput.query.bodyPoseFrame.reset();
        auto shape = ResolveShapeChange(impl, command, capturedInput, previous.publication, descriptor, previous.capsule, previous.stance);
        if (shape.HasError())
            return Result<CharacterShapeMovementCandidate>::Failure(shape.ErrorValue());
        // A platform can tilt around the rider's root without translating it, changing clearance for the resized capsule.
        const auto &frame = input.query.bodyPoseFrame;
        const bool endpointChanged = frame && (frame->sourcePose != frame->predictedPose || carryDisplacement != Math::Vec3{});
        if (shape.Value().status == CharacterShapeChangeStatus::Applied && endpointChanged &&
            !SameCapsule(previous.capsule, shape.Value().effectiveCapsule)) {
            auto transported = previous.publication;
            transported.position += carryDisplacement;
            shape = ResolveShapeChange(impl, command, input, transported, descriptor, previous.capsule, previous.stance);
            if (shape.HasError())
                return Result<CharacterShapeMovementCandidate>::Failure(shape.ErrorValue());
        }
        candidate.change = shape.Value();
        candidate.geometryChanged = !SameCapsule(previous.capsule, candidate.change->effectiveCapsule);
        if (candidate.geometryChanged)
            candidate.publication.position = BottomPreservingPosition(previous.publication.position, descriptor.up, previous.capsule,
                                                                      candidate.change->effectiveCapsule);
        candidate.capsule = candidate.change->effectiveCapsule;
        return Result<CharacterShapeMovementCandidate>::Success(candidate);
    }

    /** @brief Completes typed detach outcomes without transferring velocity from a stale or blocked support. */
    void FinalizePlatformDeparture(CharacterMovementResult &movement, const CharacterMovementRequest &command,
                                   const CharacterPlatformCarry &carry, const Math::Vec3 previousGravity, const Math::Vec3 up) {
        const bool stale = carry.continuity != PlatformContinuity::Continuous;
        if (!command.detachPlatformRequested && !movement.platformCarryRejected && !(stale && !movement.platformAttached))
            return;
        ClearGroundEvidence(movement, up);
        movement.platformAttachmentChange =
            stale ? CharacterPlatformAttachmentChange::Stale : CharacterPlatformAttachmentChange::Detached;
        if (command.detachPlatformRequested && movement.termination == CharacterMovementTermination::Complete)
            movement.gravityVelocityMetersPerSecond = previousGravity + carry.startLeaveVelocity;
    }

    /** @brief Stages shape clearance and resolves movement with the candidate capsule before any publication. */
    [[nodiscard]] Result<CharacterMovementResult> ResolveControllerMovement(auto &impl, const CharacterMovementRequest &command,
                                                                            const CharacterFixedTickInput &input,
                                                                            const CharacterControllerMotionInput &previous,
                                                                            CharacterControllerDescriptor descriptor) {
        if (command.filterChange)
            descriptor.selectors = *command.filterChange;
        const auto carry = PreparePlatformCarry(impl, previous.publication, previous.platformAttachment, descriptor, input);
        if (carry.HasError())
            return Result<CharacterMovementResult>::Failure(carry.ErrorValue());
        auto framedInput = input;
        framedInput.query.bodyPoseFrame = carry.Value().bodyPoseFrame;
        const auto shape = ResolveMovementShape(impl, command, framedInput, previous, descriptor,
                                                command.detachPlatformRequested ? Math::Vec3{} : carry.Value().displacement);
        if (shape.HasError())
            return Result<CharacterMovementResult>::Failure(shape.ErrorValue());
        const auto &candidate = shape.Value();
        descriptor.capsule = candidate.capsule;
        // The crouch profile is authored against standing geometry, not the temporary query capsule.
        descriptor.crouchedCapsule.reset();
        const auto resolved =
            ResolveMovementResult(impl, command, candidate.publication, framedInput, descriptor, previous.gravityVelocity, carry.Value());
        if (resolved.HasError())
            return Result<CharacterMovementResult>::Failure(resolved.ErrorValue());
        CharacterMovementResult movement = std::move(resolved).Value();
        movement.shapeChange = candidate.change;
        // A fresh probe may select a replacement generation, but cannot renew the stale binding in this tick.
        const bool staleSupport = carry.Value().continuity == PlatformContinuity::DiscontinuousPose && previous.platformAttachment &&
                                  SamePlatformBase(*previous.platformAttachment, movement);
        if (staleSupport || (candidate.geometryChanged && !input.query.sweep)) {
            ClearGroundEvidence(movement, descriptor.up);
        }
        if (const auto attachment = ResolveValidatedPlatformAttachment(impl, movement, framedInput, descriptor, previous.platformAttachment,
                                                                       carry.Value().predicted);
            attachment.HasError())
            return Result<CharacterMovementResult>::Failure(attachment.ErrorValue());
        FinalizePlatformDeparture(movement, command, carry.Value(), previous.gravityVelocity, descriptor.up);
        // Derive facts from the final support state, including geometry revalidation.
        if (previous.publication.grounded != movement.grounded)
            movement.groundTransition = movement.grounded ? CharacterGroundTransition::Landed : CharacterGroundTransition::LeftGround;
        else
            movement.groundTransition = CharacterGroundTransition::None;
        return FinalizeResolvedMovement(impl, std::move(movement), descriptor, previous.publication.position);
    }

    /** @brief Builds and validates one immutable post-tick publication candidate. */
    [[nodiscard]] Result<CharacterLocomotionSnapshot> BuildLocomotionSnapshot(const CharacterControllerRecord &record,
                                                                              const CharacterMovementRequest &command,
                                                                              const CharacterMovementResult &movement,
                                                                              const std::uint64_t tick) {
        if (record.publication.publicationRevision == std::numeric_limits<std::uint64_t>::max() ||
            record.stateRevision == std::numeric_limits<std::uint64_t>::max())
            return Result<CharacterLocomotionSnapshot>::Failure(MakeError(CharacterErrors::PublicationRevisionExhausted));

        const std::uint64_t nextPublicationRevision = record.publication.publicationRevision + 1;
        const std::uint64_t nextStateRevision = record.stateRevision + 1;
        const CharacterTransformPublication publication{command.controller,
                                                        tick,
                                                        nextPublicationRevision,
                                                        movement.finalPosition,
                                                        movement.finalHeading,
                                                        movement.up,
                                                        movement.grounded,
                                                        movement.platformAttached,
                                                        movement.groundingRevalidationRequired,
                                                        CharacterTransformAuthority::CharacterController};
        CharacterLocomotionSnapshot snapshot{command.controller, tick,           nextStateRevision, movement,
                                             publication,        record.capsule, record.stance};
        snapshot.selectors = command.filterChange.value_or(record.descriptor.selectors);
        if (movement.shapeChange.has_value()) {
            snapshot.capsule = movement.shapeChange->effectiveCapsule;
            snapshot.stance = movement.shapeChange->effectiveStance;
        }
        if (const auto valid = ValidateCharacterLocomotionSnapshot(snapshot, record.descriptor); valid.HasError())
            return Result<CharacterLocomotionSnapshot>::Failure(valid.ErrorValue());
        return Result<CharacterLocomotionSnapshot>::Success(snapshot);
    }

    /** @brief Appends one candidate's bounded contact prefix and accounts for its observed contacts. */
    void AccumulateMovementContacts(auto &impl, const CharacterMovementResult &movement, const CharacterFixedTickInput &input) {
        if (input.metrics != nullptr)
            input.metrics->snapshot.contacts += movement.contactCount;
        for (std::uint32_t contactIndex{}; contactIndex < movement.contactCount; ++contactIndex)
            static_cast<void>(impl.fastPath.TryAppendContact(movement.contacts[contactIndex]));
    }

    /** @brief Resolves final commands into validated movement candidates without mutating records. */
    [[nodiscard]] Result<std::uint32_t> ResolveCommandFrame(auto &impl, const CharacterFixedTickInput &input,
                                                            const std::uint64_t sceneAttempt = 0) {
        std::uint32_t applied{};
        auto &movementResults = impl.fastPath.MovementResults();
        for (std::size_t index = 0; index < impl.fastPath.CommandScratch().size(); ++index) {
            const CharacterMovementRequest &command = impl.fastPath.CommandScratch()[index].request;
            if (!IsFinalCommand(impl.fastPath.CommandScratch(), index))
                continue;
            if (sceneAttempt != 0 && command.rootMotion && command.rootMotion->source.attempt != sceneAttempt)
                return Result<std::uint32_t>::Failure(MakeError(CharacterErrors::CommandOrderInvalid));
            CharacterControllerMotionInput previous;
            CharacterControllerDescriptor descriptor;
            bool spawned{};
            {
                const auto registryLock = impl.synchronization.LockRegistry();
                const auto record = impl.controllers.Resolve(command.controller);
                if (record.HasError())
                    return Result<std::uint32_t>::Failure(record.ErrorValue());
                descriptor = record.Value()->descriptor;
                previous = CaptureControllerMotion(*record.Value());
                spawned = record.Value()->spawned;
            }
            if (input.observer.movement)
                input.observer.movement(input.observer.context, command);
            if (impl.state.load() != CharacterWorldState::Active)
                return Result<std::uint32_t>::Failure(MakeError(CharacterErrors::InvalidState));
            if (spawned) {
                impl.debug.Begin(command.controller, input.query.sweep != nullptr);
                const auto resolved = ResolveControllerMovement(impl, command, input, previous, descriptor);
                impl.debug.End();
                if (resolved.HasError())
                    return Result<std::uint32_t>::Failure(resolved.ErrorValue());
                CharacterMovementResult movement = std::move(resolved).Value();
                AccumulateMovementContacts(impl, movement, input);
                movementResults.push_back(std::move(movement));
            }
            ++applied;
        }

        if (impl.state.load() != CharacterWorldState::Active)
            return Result<std::uint32_t>::Failure(MakeError(CharacterErrors::InvalidState));
        return Result<std::uint32_t>::Success(applied);
    }

    /** @brief Validates all staged publications while registry and publication state are frozen. */
    [[nodiscard]] Result<void> PreflightCommandFrame(auto &impl, const std::uint64_t tick) {
        if (impl.published.publicationRevision == std::numeric_limits<std::uint64_t>::max())
            return Result<void>::Failure(MakeError(CharacterErrors::PublicationRevisionExhausted));
        std::size_t movementResultIndex{};
        for (std::size_t index = 0; index < impl.fastPath.CommandScratch().size(); ++index) {
            if (!IsFinalCommand(impl.fastPath.CommandScratch(), index))
                continue;
            const CharacterMovementRequest &command = impl.fastPath.CommandScratch()[index].request;
            const auto record = impl.controllers.Resolve(command.controller);
            if (record.HasError())
                return Result<void>::Failure(record.ErrorValue());
            if (!record.Value()->spawned)
                continue;
            if (movementResultIndex >= impl.fastPath.MovementResults().size())
                return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
            if (const auto snapshot =
                    BuildLocomotionSnapshot(*record.Value(), command, impl.fastPath.MovementResults()[movementResultIndex], tick);
                snapshot.HasError())
                return Result<void>::Failure(snapshot.ErrorValue());
            ++movementResultIndex;
        }
        return Result<void>::Success();
    }

    /** @brief Projects once from the previous committed record and the final preflighted candidate. */
    void StageMovementEvents(auto &impl, const CharacterControllerRecord &record, const CharacterLocomotionSnapshot &candidate) noexcept {
        CharacterEventPreviousState previous;
        if (record.locomotion) {
            const auto &movement = record.locomotion->movement;
            previous = {movement.grounded, movement.sliding, movement.collisions, movement.groundSurface};
        } else {
            previous.grounded = record.publication.grounded;
        }
        auto projection = ProjectCharacterMovementEvents(previous, candidate, record.descriptor);
        for (std::uint8_t index{}; index < projection.count; ++index) {
            projection.events[index].streamPublicationRevision = impl.published.publicationRevision + 1;
            static_cast<void>(impl.fastPath.TryAppendEvent(projection.events[index]));
        }
    }

    /** @brief Preserve complete resident terminal state independently of bounded event retention. */
    void StageTerminalStates(auto &impl) noexcept {
        for (std::uint32_t index{}; index < impl.controllerGenerations.size(); ++index) {
            const CharacterControllerHandle handle{impl.descriptor.sceneGeneration,
                                                   impl.descriptor.identity,
                                                   {index, impl.controllerGenerations[index]}};
            const auto *record = impl.controllers.TryResolve(handle);
            if (record == nullptr)
                continue;
            if (record->locomotion) {
                impl.fastPath.StageTerminalState(ProjectCharacterTerminalState(*record->locomotion));
                continue;
            }
            CharacterEventTerminalState terminal;
            terminal.controller = handle;
            terminal.sourceTick = record->publication.sourceTick;
            terminal.stateRevision = record->stateRevision;
            terminal.publicationRevision = record->publication.publicationRevision;
            terminal.grounded = record->publication.grounded;
            impl.fastPath.StageTerminalState(terminal);
        }
    }

    /** @brief Commits one final command and its already-preflighted immutable publication. */
    [[nodiscard]] Result<void> CommitCommand(auto &impl, const CharacterFrozenMovement &frozen, const std::uint64_t tick,
                                             std::size_t &movementResultIndex) {
        const auto &command = frozen.request;
        const auto record = impl.controllers.ResolveMutable(command.controller);
        if (record.HasError())
            return Result<void>::Failure(record.ErrorValue());
        if (!frozen.sceneOnly) {
            record.Value()->lastMovement = command;
            record.Value()->lastSequence = command.sequence;
        }
        if (!record.Value()->spawned)
            return Result<void>::Success();
        if (movementResultIndex >= impl.fastPath.MovementResults().size())
            return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
        const auto snapshot =
            BuildLocomotionSnapshot(*record.Value(), command, impl.fastPath.MovementResults()[movementResultIndex++], tick);
        if (snapshot.HasError())
            return Result<void>::Failure(snapshot.ErrorValue());
        CharacterLocomotionSnapshot committed = std::move(snapshot).Value();
        StageMovementEvents(impl, *record.Value(), committed);
        if (command.filterChange)
            record.Value()->descriptor.selectors = *command.filterChange;
        record.Value()->capsule = committed.capsule;
        record.Value()->stance = committed.stance;
        record.Value()->publication = committed.transform;
        record.Value()->stateRevision = committed.stateRevision;
        record.Value()->locomotion = std::move(committed);
        if (command.rootMotion.has_value())
            record.Value()->lastRootMotion = command.rootMotion->source;
        impl.debug.Commit(command.controller, tick, impl.descriptor.physicsSnapshotRevision);
        return Result<void>::Success();
    }

    /** @brief Adopts the preflighted frame while registry and publication ownership are held. */
    [[nodiscard]] Result<void> CommitPreflightedFrame(auto &impl, const std::uint64_t tick) {
        impl.fastPath.BeginEventFrame();
        std::size_t movementResultIndex{};
        for (std::size_t index = 0; index < impl.fastPath.CommandScratch().size(); ++index) {
            if (!IsFinalCommand(impl.fastPath.CommandScratch(), index))
                continue;
            if (const auto committed = CommitCommand(impl, impl.fastPath.CommandScratch()[index], tick, movementResultIndex);
                committed.HasError())
                return committed;
        }
        StageTerminalStates(impl);
        return Result<void>::Success();
    }

    /** @brief Resolves and commits one fixed-tick frame without exposing mutable pipeline storage. */
    [[nodiscard]] Result<std::uint32_t> ApplyCommandFrame(auto &impl, const CharacterFixedTickInput &input) {
        const auto resolved = ResolveCommandFrame(impl, input);
        if (resolved.HasError())
            return Result<std::uint32_t>::Failure(resolved.ErrorValue());
        const auto registryLock = impl.synchronization.LockRegistry();
        const auto publicationLock = impl.synchronization.LockPublication();
        if (const auto valid = PreflightCommandFrame(impl, input.tick); valid.HasError())
            return Result<std::uint32_t>::Failure(valid.ErrorValue());
        if (const auto committed = CommitPreflightedFrame(impl, input.tick); committed.HasError())
            return Result<std::uint32_t>::Failure(committed.ErrorValue());
        return resolved;
    }

    /** @brief Replaces the coherent tick marker with publication ownership held. */
    void PublishTick(auto &impl, const std::uint64_t tick, const std::uint32_t applied) noexcept {
        impl.published.completedTick = tick;
        ++impl.published.publicationRevision;
        impl.published.appliedCommands = applied;
        CharacterEventCapture frame;
        frame.status = CharacterEventCaptureStatus::Captured;
        frame.sceneGeneration = impl.descriptor.sceneGeneration;
        frame.world = impl.descriptor.identity;
        frame.physicsWorld = impl.descriptor.physicsWorld;
        frame.tick = tick;
        frame.publicationRevision = impl.published.publicationRevision;
        impl.fastPath.PublishEventFrame(frame);
    }

    /** @brief Emits one optional phase observation without exposing pipeline storage. */
    void ObservePhase(const CharacterFixedTickInput &input, const CharacterTickPhase phase) noexcept {
        if (input.observer.phase)
            input.observer.phase(input.observer.context, phase, input.tick);
    }
}  // namespace Horo::Character::Detail
