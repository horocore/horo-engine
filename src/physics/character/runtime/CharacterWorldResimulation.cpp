#include "../../PhysicsWorldInternal.h"
#include "CharacterWorldInternal.h"
#include "Horo/Physics/PhysicsWorld.h"

namespace Horo::Character::Detail {
    namespace {
        using JournalResult = Result<std::unique_ptr<CharacterMovementJournal>>;
        using ReplayResult = Result<std::vector<CharacterReplayEndpoint>>;

        /** @brief Require a fully committed owner outside callbacks and placement operations. */
        Result<void> CheckReplayOwner(const auto &impl) {
            if (auto ready = RequirePlacementMutation(impl); ready.HasError())
                return ready;
            if (impl.state.load() != CharacterWorldState::Active)
                return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
            if (!impl.settings.Values().history.Enabled())
                return Result<void>::Failure(MakeError(CharacterErrors::OperationUnsupported));
            return Result<void>::Success();
        }

        /** @brief Revalidate the whole spawn roster, including controllers without movement commands. */
        Result<void> CheckReplayRoster(const auto &impl, const auto &roster, const CancellationToken &lifetime) {
            const auto registryLock = impl.synchronization.LockRegistry();
            for (const auto &spawn : roster) {
                if (lifetime.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(Physics::PhysicsErrors::QueryCancelled));
                const auto *record = impl.controllers.TryResolve(spawn.source);
                if (!record)
                    return Result<void>::Failure(MakeError(CharacterErrors::HandleStale));
                if (!record->spawned || record->reservedTeleportTick)
                    return Result<void>::Failure(MakeError(CharacterErrors::InvalidState));
                // Only the latest teleport tick survives. Earlier prefixes may contain another unrecorded placement.
                if (record->lastTeleportTick)
                    return Result<void>::Failure(
                        MakeError(CharacterErrors::OperationUnsupported, "Spawn replay requires a movement history free of teleports."));
            }
            return Result<void>::Success();
        }

        /** @brief Remap exact source handles into a disposable world and use its ordinary fixed-tick pipeline. */
        Result<void> RunPrefix(CharacterWorld &candidate, const CharacterWorldDescriptor &initial, const auto &map, const auto frames,
                               std::span<const CharacterMovementRequest> commands, const auto &context, const CancellationToken &lifetime) {
            auto tick = candidate.PublishedTick().completedTick;
            for (const auto &frame : frames) {
                if (lifetime.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(Physics::PhysicsErrors::QueryCancelled));
                ++tick;
                if (frame.owner != initial || frame.tick != tick)
                    return Result<void>::Failure(MakeError(CharacterErrors::CommandOrderInvalid));
                for (auto command : commands.subspan(frame.offset, frame.count)) {
                    if (lifetime.IsCancellationRequested())
                        return Result<void>::Failure(MakeError(Physics::PhysicsErrors::QueryCancelled));
                    command.controller = map(command.controller);
                    if (!command.controller.IsValid())
                        return Result<void>::Failure(MakeError(CharacterErrors::HandleStale));
                    const auto queued = candidate.QueueMovementCommand(command);
                    if (queued.HasError())
                        return Result<void>::Failure(queued.ErrorValue());
                    if (queued.Value().status != CharacterCommandAdmissionStatus::Deferred)
                        return Result<void>::Failure(MakeError(CharacterErrors::CapacityExceeded));
                }
                const auto advanced = candidate.AdvanceFixedTick(
                    {.tick = tick, .sceneGeneration = initial.sceneGeneration, .fixedDelta = frame.delta, .query = context(tick)});
                if (advanced.HasError())
                    return Result<void>::Failure(advanced.ErrorValue());
            }

            return Result<void>::Success();
        }

        /** @brief Copy observations without leaking the disposable generation or transferring mutation authority. */
        ReplayResult ReadEndpoints(const auto &candidate, const auto &roster, std::span<const CharacterControllerHandle> handles,
                                   const CancellationToken &lifetime) {
            std::vector<CharacterReplayEndpoint> endpoints;
            endpoints.reserve(handles.size());
            const auto registryLock = candidate.synchronization.LockRegistry();
            for (std::size_t i = 0; i < handles.size(); ++i) {
                const auto *record = candidate.controllers.TryResolve(handles[i]);
                if (!record)
                    return ReplayResult::Failure(MakeError(CharacterErrors::HandleStale));
                const auto &pose = record->publication;
                const auto velocity = record->locomotion ? record->locomotion->movement.achievedVelocityMetersPerSecond : Math::Vec3{};
                endpoints.push_back({roster[i].source, pose.position, pose.heading, velocity, record->stance, pose.grounded});
            }
            if (lifetime.IsCancellationRequested())
                return ReplayResult::Failure(MakeError(Physics::PhysicsErrors::QueryCancelled));
            return ReplayResult::Success(std::move(endpoints));
        }
    }  // namespace

    /** @copydoc CharacterSceneFixedAccess::ReplayFromCheckpoint */
    Result<RestoredCharacterWorld> CharacterSceneFixedAccess::ReplayFromCheckpoint(
        const CharacterWorld &source, Physics::PhysicsWorld &physics, const CharacterCheckpoint &checkpoint,
        const CharacterMovementJournal &history, std::uint64_t through, const CancellationToken &lifetime) {
        using Output = Result<RestoredCharacterWorld>;
        const auto &impl = *source.impl_;
        if (auto ready = CheckReplayOwner(impl); ready.HasError())
            return Output::Failure(ready.ErrorValue());
        const auto &limits = impl.settings.Values().history;
        const auto bytes = sizeof(CharacterMovementJournal) + std::uint64_t{history.frameLimit_} * sizeof(CharacterMovementJournal::Frame) +
                           std::uint64_t{history.commandLimit_} * sizeof(CharacterMovementRequest);
        if (!history.roster_.empty())
            return Output::Failure(MakeError(CharacterErrors::OperationUnsupported));
        if (history.frameLimit_ > limits.maximumCheckpoints || bytes > limits.maximumBytes)
            return Output::Failure(MakeError(CharacterErrors::CapacityExceeded));
        auto restored = RestoreCheckpoint(source, physics, checkpoint, lifetime);
        if (restored.HasError())
            return restored;
        const auto &fork = restored.Value();
        auto &candidate = *fork.world;
        const auto start = candidate.PublishedTick().completedTick;
        if (candidate.TickStatistics().pendingCommands)
            return Output::Failure(MakeError(CharacterErrors::InvalidState, "Replay requires a checkpoint taken before input admission."));
        if (through <= start || through > impl.published.completedTick || through - start > history.frames_.size())
            return Output::Failure(MakeError(CharacterErrors::CommandOrderInvalid));
        if (through - start > limits.maximumResimulationTicks)
            return Output::Failure(MakeError(CharacterErrors::CapacityExceeded));
        {
            const auto lock = impl.synchronization.LockRegistry();
            for (const auto &[original, mapped] : fork.controllers) {
                const auto *live = impl.controllers.TryResolve(original);
                const auto *saved = candidate.impl_->controllers.TryResolve(mapped);
                if (!live || !saved)
                    return Output::Failure(MakeError(CharacterErrors::HandleStale));
                if (live->lastTeleportTick != saved->lastTeleportTick)
                    return Output::Failure(MakeError(CharacterErrors::OperationUnsupported));
            }
        }
        CharacterPhysicsQueryAdapter adapter(physics);
        const auto context = [&](std::uint64_t tick) {
            return adapter.Context(QueryExpectations(*candidate.impl_, tick));
        };
        const auto map = [&](CharacterControllerHandle handle) {
            const auto entry = std::ranges::lower_bound(fork.controllers, handle, {}, &decltype(fork.controllers)::value_type::first);
            return entry != fork.controllers.end() && entry->first == handle ? entry->second : CharacterControllerHandle{};
        };
        auto replay = RunPrefix(candidate, impl.descriptor, map, std::span{history.frames_}.first(through - start), history.commands_,
                                context, lifetime);
        if (replay.HasError())
            return Output::Failure(replay.ErrorValue());
        if (lifetime.IsCancellationRequested())
            return Output::Failure(MakeError(Physics::PhysicsErrors::QueryCancelled));
        return restored;
    }

    /** @copydoc CharacterSceneFixedAccess::PrepareSpawnReplay */
    JournalResult CharacterSceneFixedAccess::PrepareSpawnReplay(const CharacterWorld &world, std::uint32_t frames, std::uint32_t commands) {
        const auto &impl = *world.impl_;
        if (auto ready = CheckReplayOwner(impl); ready.HasError())
            return JournalResult::Failure(ready.ErrorValue());
        if (impl.published.completedTick != 0 || impl.pendingCommands.load() != 0)
            return JournalResult::Failure(MakeError(CharacterErrors::InvalidState));

        const auto &budget = impl.settings.Values().history;
        const auto registryLock = impl.synchronization.LockRegistry();
        const auto count = impl.controllers.Statistics().active;
        const auto bytes = sizeof(CharacterMovementJournal) + std::uint64_t{frames} * sizeof(CharacterMovementJournal::Frame) +
                           std::uint64_t{commands} * sizeof(CharacterMovementRequest) + count * sizeof(CharacterMovementJournal::Spawn);
        if (!count || frames > budget.maximumCheckpoints || bytes > budget.maximumBytes)
            return JournalResult::Failure(MakeError(CharacterErrors::CapacityExceeded));
        auto prepared = PrepareJournal(world, frames, commands);
        if (prepared.HasError())
            return prepared;
        auto &history = *prepared.Value();
        history.initial_ = impl.descriptor;
        try {
            history.roster_.reserve(count);
            for (std::uint32_t slot = 0; slot < impl.controllerGenerations.size(); ++slot) {
                const CharacterControllerHandle handle{impl.descriptor.sceneGeneration,
                                                       impl.descriptor.identity,
                                                       {slot, impl.controllerGenerations[slot]}};
                const auto *record = impl.controllers.TryResolve(handle);
                if (!record)
                    continue;
                if (!record->spawned || record->lastTeleportTick || record->reservedTeleportTick)
                    return JournalResult::Failure(MakeError(CharacterErrors::InvalidState));
                history.roster_.push_back({handle, record->descriptor, record->publication.position, record->publication.heading});
            }
            return prepared;
        } catch (const std::bad_alloc &) {
            return JournalResult::Failure(MakeError(CharacterErrors::CapacityExceeded));
        }
    }

    /** @copydoc CharacterSceneFixedAccess::ReplayFromSpawn */
    ReplayResult CharacterSceneFixedAccess::ReplayFromSpawn(const CharacterWorld &world, Physics::PhysicsWorld &physics,
                                                            const CharacterMovementJournal &history, std::uint64_t through,
                                                            const CancellationToken &lifetime) {
        const auto &impl = *world.impl_;
        if (auto ready = CheckReplayOwner(impl); ready.HasError())
            return ReplayResult::Failure(ready.ErrorValue());
        if (physics.impl_->runtime->ownerThread != std::this_thread::get_id())
            return ReplayResult::Failure(MakeError(Physics::PhysicsErrors::ThreadAffinityViolation));
        const auto &initial = history.initial_;
        if (history.roster_.empty() || initial != impl.descriptor || initial.physicsWorld != physics.Identity())
            return ReplayResult::Failure(MakeError(CharacterErrors::CapabilityStale));
        if (!physics.impl_->HasIdleSolver() || physics.PublishedTick().publicationRevision != initial.physicsSnapshotRevision)
            return ReplayResult::Failure(MakeError(CharacterErrors::QuerySnapshotStale));
        if (through > impl.settings.Values().history.maximumResimulationTicks)
            return ReplayResult::Failure(MakeError(CharacterErrors::CapacityExceeded));
        if (!through || through > history.frames_.size() || through > impl.published.completedTick)
            return ReplayResult::Failure(MakeError(CharacterErrors::CommandOrderInvalid));
        if (auto roster = CheckReplayRoster(impl, history.roster_, lifetime); roster.HasError())
            return ReplayResult::Failure(roster.ErrorValue());

        // Recreate authored spawn in a fresh generation. No live registry, callbacks or event streams are shared.
        auto prepared = CharacterWorld::Prepare({initial.sceneGeneration, initial.physicsWorld, initial.collisionFilterGeneration,
                                                 initial.originGeneration, initial.physicsSnapshotRevision},
                                                impl.settings, impl.surfaces);
        if (prepared.HasError())
            return ReplayResult::Failure(prepared.ErrorValue());
        auto &candidate = *prepared.Value();
        CharacterPhysicsQueryAdapter adapter(physics);
        try {
            std::vector<CharacterControllerHandle> handles;
            handles.reserve(history.roster_.size());
            for (const auto &spawn : history.roster_) {
                if (lifetime.IsCancellationRequested())
                    return ReplayResult::Failure(MakeError(Physics::PhysicsErrors::QueryCancelled));
                auto descriptor = spawn.descriptor;
                descriptor.characterWorld = candidate.Descriptor().identity;
                const auto created = candidate.CreateController(descriptor);
                if (created.HasError())
                    return ReplayResult::Failure(created.ErrorValue());
                handles.push_back(created.Value());
            }
            if (auto active = candidate.Activate(); active.HasError())
                return ReplayResult::Failure(active.ErrorValue());
            const auto context = [&](std::uint64_t tick) {
                return adapter.Context(QueryExpectations(*candidate.impl_, tick));
            };
            for (std::size_t i = 0; i < handles.size(); ++i) {
                if (lifetime.IsCancellationRequested())
                    return ReplayResult::Failure(MakeError(Physics::PhysicsErrors::QueryCancelled));
                const auto &source = history.roster_[i];
                const auto spawn = candidate.SpawnControllerWithHeading(handles[i], context(0), source.heading);
                if (spawn.HasError())
                    return ReplayResult::Failure(spawn.ErrorValue());
                if (spawn.Value().publication.position != source.position)
                    return ReplayResult::Failure(MakeError(CharacterErrors::QuerySnapshotStale));
            }
            const auto map = [&](CharacterControllerHandle source) {
                const auto &roster = history.roster_;
                const auto entry = std::ranges::lower_bound(roster, source.slot.index, {}, [](const auto &spawn) {
                    return spawn.source.slot.index;
                });
                if (entry == roster.end() || entry->source != source)
                    return CharacterControllerHandle{};
                return handles[static_cast<std::size_t>(entry - roster.begin())];
            };
            const auto replay =
                RunPrefix(candidate, initial, map, std::span{history.frames_}.first(through), history.commands_, context, lifetime);
            if (replay.HasError())
                return ReplayResult::Failure(replay.ErrorValue());
            return ReadEndpoints(*candidate.impl_, history.roster_, handles, lifetime);
        } catch (const std::bad_alloc &) {
            return ReplayResult::Failure(MakeError(CharacterErrors::CapacityExceeded));
        }
    }
}  // namespace Horo::Character::Detail
