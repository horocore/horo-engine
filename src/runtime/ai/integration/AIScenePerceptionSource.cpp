#include "Horo/AI/AIScenePerceptionSource.h"

#include "AISceneRuntimeDetail.h"
#include "Horo/AI/AIErrors.h"
#include "Horo/AI/DecisionGraphCompiler.h"
#include "Horo/AI/PerceptionEventRouting.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"

#include <algorithm>
#include <limits>
#include <new>
#include <utility>

namespace Horo::AI {
    namespace {
        /** @brief Selects only active agents with admitted Perception descriptors. */
        [[nodiscard]] bool HasActiveEndpoints(const Detail::AgentRuntimeState &agent) noexcept {
            return !agent.retired && agent.record.state == AiAgentActivationState::Active && agent.perceptionEndpoints;
        }

        /** @brief Creates only the listeners that consume scheduled native work. */
        [[nodiscard]] Result<void> PrepareNativeListeners(const AiScenePerceptionExecution &policy, const Detail::AgentRuntimeState &agent,
                                                          Detail::SceneAgentPerception &recipient, std::size_t &remaining) {
            const auto endpoints = agent.perceptionEndpoints;
            const auto owner = agent.record.owner;
            const auto handle = agent.record.handle;
            const auto cancellation = agent.cancellation.Token();
            const auto listeners = endpoints->registry->Listeners();
            const auto contracts = policy.generation->Contracts();
            recipient.senses.reserve(endpoints->listeners.size());
            for (const auto identity : endpoints->listeners) {
                const auto listener = std::ranges::lower_bound(listeners, identity, {}, [](const auto &entry) {
                    return entry.descriptor.identity;
                });
                const auto sense = listener->descriptor.sense;
                if (IsGameplayEventSense(sense))
                    continue;
                const auto contract = std::ranges::lower_bound(contracts, sense, {}, [](const PerceptionSenseContract &entry) {
                    return entry.sense.identity;
                });
                if (contract == contracts.end() || contract->sense.identity != sense)
                    return Result<void>::Failure(
                        MakeError(AIErrors::PerceptionDependencyMissing, "No admitted native producer owns this listener."));
                const auto units = Detail::PerceptionSenseWorkUnits(*contract);
                if (units > remaining)
                    return Result<void>::Failure(MakeError(AIErrors::SchedulerBudgetExhausted));
                auto instance = policy.generation->Create(policy.generation, sense, *endpoints->registry, policy.capabilities,
                                                          {handle, ProjectPerceptionSource(owner), identity, cancellation});
                if (instance.HasError())
                    return Result<void>::Failure(instance.ErrorValue());
                recipient.senses.push_back({std::move(instance).Value(),
                                            {.listener = owner,
                                             .sense = sense,
                                             .radiusMillimeters = policy.radiusMillimeters,
                                             .visibleLayers = policy.visibleLayers,
                                             .maximumCandidates = contract->maximumCandidates}});
                recipient.workUnits += units;
                if (policy.scheduling == AiScenePerceptionScheduling::FullPopulation)
                    remaining -= units;
            }
            return Result<void>::Success();
        }

        /** @brief Creates an exact recipient's memory and bounded listener execution state. */
        [[nodiscard]] Result<std::shared_ptr<Detail::SceneAgentPerception>> PrepareRecipient(const AiScenePerceptionExecution &policy,
                                                                                             const Detail::AgentRuntimeState &agent,
                                                                                             std::size_t &remaining) {
            using Recipient = Result<std::shared_ptr<Detail::SceneAgentPerception>>;
            if (!HasActiveEndpoints(agent) || agent.perceptionEndpoints->listeners.empty())
                return Recipient::Success(nullptr);
            auto memory = AIPerceptionMemory::Create(agent.record.owner.runtime.value, agent.record.handle, policy.memory);
            if (memory.HasError())
                return Recipient::Failure(memory.ErrorValue());
            auto recipient = std::make_shared<Detail::SceneAgentPerception>(Detail::SceneAgentPerception{std::move(memory).Value()});
            if (const auto &projection = agent.perceptionEndpoints->blackboardProjection) {
                const auto admitted = projection->Validate(*agent.schema);
                if (admitted.HasError())
                    return Recipient::Failure(admitted.ErrorValue());
                recipient->projectionCapacity = admitted.Value();
            }
            if (auto prepared = PrepareNativeListeners(policy, agent, *recipient, remaining); prepared.HasError())
                return Recipient::Failure(prepared.ErrorValue());
            return Recipient::Success(std::move(recipient));
        }

        /** @brief Validates the shared execution policy before allocating or calling factories. */
        [[nodiscard]] Result<void> ValidatePerceptionExecution(const AiScenePerceptionExecution &policy) {
            constexpr auto allCapabilityBits = (std::uint32_t{1} << static_cast<unsigned>(PerceptionCapability::Count)) - 1;
            if (!policy.generation || !policy.generation->CanAdmit())
                return Result<void>::Failure(MakeError(AIErrors::RuntimeUnavailable));
            if (policy.memory.fixedStep.count() <= 0)
                return Result<void>::Failure(MakeError(AIErrors::PerceptionMemoryInvalid));
            if (policy.radiusMillimeters > PerceptionSpatialLimits::RadiusMillimeters || policy.visibleLayers == 0 ||
                policy.workUnitsPerTick == 0 || policy.workUnitsPerTick > AiTaskSchedulerSettings::HardWorkUnits ||
                (policy.scheduling != AiScenePerceptionScheduling::FullPopulation &&
                 policy.scheduling != AiScenePerceptionScheduling::RotateUnderBudget) ||
                (policy.capabilities.bits & ~allCapabilityBits) != 0)
                return Result<void>::Failure(MakeError(AIErrors::PerceptionSpatialInvalid));
            return Result<void>::Success();
        }

        /** @brief Holds an owner-lane fence across provider callbacks and rollback. */
        struct PerceptionCallbackScope final {
            bool &active;

            explicit PerceptionCallbackScope(bool &flag) noexcept : active(flag) {
                active = true;
            }

            ~PerceptionCallbackScope() {
                active = false;
            }
        };

        /** @brief Checks a weak observation source with the exact current scene generation. */
        [[nodiscard]] bool ViewSourceAlive(void *context, const PerceptionSourceRef &source) {
            const auto &view = *static_cast<const Runtime::RuntimeSceneView *>(context);
            return source.IsValid() && view.IsCurrent() && view.RuntimeId().value == source.sceneIncarnation &&
                   view.Get({view.RuntimeId(), {source.slot, source.generation}}).HasValue();
        }

        /** @brief Visits each slot once and rotates past the first slot that spent shared work. */
        template <typename Visitor>
        Result<void> PollBudgetOrder(std::size_t count, std::size_t &cursor, bool rotating, AiWorkBudget &global, Visitor visit) {
            if (count == 0)
                return Result<void>::Success();
            auto index = rotating ? cursor % count : 0;
            bool spent = false;
            for (std::size_t visited = 0; visited < count; ++visited) {
                const auto before = global.Remaining();
                auto result = visit(index);
                // A provider can invalidate the spatial publication after spending its turn.
                if (++index == count)
                    index = 0;
                if (rotating && !spent && global.Remaining() < before) {
                    cursor = index;
                    spent = true;
                }
                if (result.HasError())
                    return result;
            }
            return Result<void>::Success();
        }

        /** @brief Quarantines only the failed listener and withdraws its observations in the same sensing window. */
        [[nodiscard]] Result<void> PollRecipient(const Runtime::RuntimeSceneView &scene, const PerceptionSpatialBroadphase &spatial,
                                                 const PerceptionSenseGeneration &generation, Detail::SceneAgentPerception &sensing,
                                                 const std::uint64_t tick, AiWorkBudget &global, bool rotating, bool hasGameplayListener) {
            AiWorkBudget budget{sensing.workUnits};
            std::optional<Error> firstFault;
            bool hasActiveListener = hasGameplayListener;
            const auto initialAllowance = global.Remaining();
            std::optional<std::size_t> firstDeferred;
            const auto poll = [&sensing, &scene, &spatial, &generation, tick, &budget, &global, rotating, &firstFault, &hasActiveListener,
                               initialAllowance, &firstDeferred](const std::size_t index) {
                auto &sense = sensing.senses[index];
                auto &instance = *sense.instance;
                const auto &binding = instance.Binding();
                if (instance.IsQuarantined()) {
                    sensing.memory.ForgetListener(binding.listenerType);
                    return Result<void>::Success();
                }
                if (rotating && global.Remaining() < Detail::PerceptionSenseWorkUnits(instance.Contract())) {
                    // A cheaper listener can spend the tail of another agent's turn without displacing the waiting listener.
                    if (!firstDeferred && global.Remaining() == initialAllowance)
                        firstDeferred = index;
                    hasActiveListener = true;
                    return Result<void>::Success();
                }
                auto polled = Detail::PollSceneSense(scene, spatial, instance, sense.query, tick, sensing.memory, {budget, global});
                if (polled.HasError())
                    return Result<void>::Failure(std::move(polled).ErrorValue());
                auto fault = std::move(polled).Value().providerFailure;
                if (!fault) {
                    hasActiveListener = true;
                    return Result<void>::Success();
                }
                if (!generation.CanAdmit() || binding.cancellation.IsCancellationRequested())
                    return Result<void>::Failure(std::move(*fault));
                instance.QuarantineAtSensePoll();
                sensing.memory.ForgetListener(binding.listenerType);
                if (!firstFault)
                    firstFault = std::move(fault);
                return Result<void>::Success();
            };
            auto result = PollBudgetOrder(sensing.senses.size(), sensing.nextSense, rotating, global, poll);
            if (firstDeferred)
                sensing.nextSense = *firstDeferred;
            if (result.HasError())
                return result;
            if (!hasActiveListener)
                sensing.suspension = firstFault ? std::move(*firstFault) : MakeError(AIErrors::RuntimeUnavailable);
            auto advanced = sensing.memory.AdvanceTo(tick);
            if (advanced.HasValue() && hasActiveListener && firstFault && !sensing.partialFailure)
                sensing.partialFailure.emplace(AiInspectionFailure{std::move(firstFault->domain), std::move(firstFault->code)});
            return advanced;
        }

        /** @brief Appends one fully admitted endpoint using exact host-captured coordinates. */
        void AppendEndpoints(const Detail::AgentRuntimeState &agent, const Math::WorldCoordinate64 position,
                             std::vector<PerceptionSpatialListener> &listeners, std::vector<PerceptionSpatialSource> &sources) {
            const auto &endpoints = *agent.perceptionEndpoints;
            const auto owner = agent.cancellation.Token();
            if (!endpoints.listeners.empty()) {
                PerceptionSpatialListener listener{.entity = agent.record.owner,
                                                   .position = position,
                                                   .filtering = endpoints.participant,
                                                   .admission = endpoints.listenerFilter,
                                                   .ownerCancellation = owner};
                const auto registered = endpoints.registry->Listeners();
                for (const auto identity : endpoints.listeners) {
                    const auto entry = std::ranges::lower_bound(registered, identity, {}, [](const auto &value) {
                        return value.descriptor.identity;
                    });
                    listener.senses[listener.senseCount++] = entry->descriptor.sense;
                }
                listeners.push_back(std::move(listener));
            }
            if (!endpoints.sources.empty()) {
                PerceptionSpatialSource source{.entity = agent.record.owner,
                                               .position = position,
                                               .layers = endpoints.participant.layers,
                                               .senseCount = endpoints.sources.size(),
                                               .team = endpoints.participant.team,
                                               .listenerMask = endpoints.participant.mask,
                                               .visibility = endpoints.participant.visibility,
                                               .ownerCancellation = owner};
                std::ranges::copy(endpoints.sources, source.senses.begin());
                sources.push_back(std::move(source));
            }
        }

        /** @brief Checks the current structural revision rather than trusting a retained entity slot. */
        [[nodiscard]] bool SceneSourceAlive(void *context, const PerceptionSourceRef &source) {
            const auto &scene = *static_cast<Runtime::RuntimeScene *>(context);
            auto view = scene.View();
            return ViewSourceAlive(&view, source);
        }

        /** @brief Owns the matching debug and paired blackboard values before any publication. */
        struct ProjectionCandidate final {
            PerceptionPublicationSnapshot snapshot;
            BlackboardCollectionValue sources{.elementKind = BlackboardValueKind::EntityReference};
            BlackboardCollectionValue positions{.elementKind = BlackboardValueKind::WorldCoordinate};
            std::size_t admittedCount{};

            /** @brief Stages both collections under the same revocable permission. */
            [[nodiscard]] Result<void> Stage(BlackboardWriteBatch &batch, const PerceptionBlackboardProjection &projection,
                                             const std::shared_ptr<const BlackboardValueAuthorization> &authorization) const {
                if (const auto source = batch.Stage({projection.sources, BlackboardValue{sources}, authorization}); source.HasError())
                    return source;
                return batch.Stage({projection.positions, BlackboardValue{positions}, authorization});
            }
        };

        /** @brief Rechecks both the subject and the observation's provenance against current policy. */
        [[nodiscard]] bool AllowsRecord(const PerceptionSpatialSnapshot &filtering, Runtime::EntityRef listener,
                                        const PerceivedStimulus &record) noexcept {
            const auto allows = [&](PerceptionSourceRef source) {
                return source.sceneIncarnation == listener.runtime.value &&
                       filtering.Allows(listener, {listener.runtime, {source.slot, source.generation}}, record.key.sense);
            };
            return allows(record.key.source) && allows(record.provenance);
        }

        /** @brief Gameplay can retire a listener, subject or emitter without destroying its Scene entity. */
        [[nodiscard]] bool ProjectionStillAllowed(const Runtime::RuntimeSceneView &scene, const PerceptionSpatialSnapshot &filtering,
                                                  const PerceptionPublicationSnapshot &publication) {
            const auto alive = [&](const PerceptionSourceRef &source) {
                return scene.Get({scene.RuntimeId(), {source.slot, source.generation}}).HasValue();
            };
            const auto &memory = publication.memory;
            return std::ranges::all_of(std::span{memory.entries}.first(memory.count), [&](const PerceivedStimulus &record) {
                return AllowsRecord(filtering, publication.listener, record) && alive(record.key.source) &&
                       (record.provenance == record.key.source || alive(record.provenance));
            });
        }

        /** @brief Filters remembered subject/provenance and bounds the complete paired projection before writes begin. */
        [[nodiscard]] ProjectionCandidate BuildProjection(const PerceptionSpatialSnapshot &filtering,
                                                          const PerceptionMemorySnapshot &memory,
                                                          const PerceptionPublicationSnapshot &identity, const std::size_t capacity) {
            ProjectionCandidate next{.snapshot = identity};
            for (std::size_t index = 0; index < memory.count; ++index) {
                const auto &record = memory.entries[index];
                if (!AllowsRecord(filtering, identity.listener, record))
                    continue;
                if (++next.admittedCount > capacity)
                    continue;
                const auto offset = next.snapshot.memory.count++;
                next.snapshot.memory.entries[offset] = record;
                next.sources.elements[next.sources.count++] =
                    BlackboardStoredEntityReference{record.key.source.sceneIncarnation, record.key.source.slot,
                                                    record.key.source.generation};
                next.positions.elements[next.positions.count++] = record.lastKnownPosition;
            }
            return next;
        }

        /** @brief Stages the complete paired batch and its capacity outcome before either may be published. */
        struct PreparedProjection final {
            BlackboardWriteBatch batch;
            std::size_t drops{};
        };

        [[nodiscard]] Result<PreparedProjection> PrepareProjectionBatch(Runtime::RuntimeSceneView scene,
                                                                        const PerceptionSpatialSnapshot &filtering,
                                                                        const Detail::AgentRuntimeState &agent,
                                                                        const AiRuntimeCapability &capability, const std::uint64_t tick) {
            using Output = Result<PreparedProjection>;
            auto &sensing = *agent.sensing;
            const auto remembered = sensing.memory.Snapshot(tick, {&scene, ViewSourceAlive});
            if (remembered.HasError())
                return Output::Failure(remembered.ErrorValue());
            const auto handle = agent.record.handle;
            const auto projected = BuildProjection(filtering, remembered.Value(), {.agent = handle, .listener = agent.record.owner},
                                                   sensing.projectionCapacity);
            auto opened = capability.BeginBlackboardWrite(handle);
            if (opened.HasError())
                return Output::Failure(opened.ErrorValue());
            auto batch = std::move(opened).Value();
            const auto &keys = *agent.perceptionEndpoints->blackboardProjection;
            if (const auto staged = projected.Stage(batch, keys, filtering.ReadAuthorization()); staged.HasError())
                return Output::Failure(staged.ErrorValue());
            return Output::Success({std::move(batch), projected.admittedCount - projected.snapshot.memory.count});
        }
    }  // namespace

    /** @copydoc Detail::PerceptionGroupPublication::PrepareScene */
    Result<Detail::PerceptionGroupPublication> Detail::PerceptionGroupPublication::PrepareScene(
        PerceptionSpatialBroadphase &spatial, const Runtime::RuntimeSceneView &scene, const std::uint64_t revision,
        const std::span<const AiScenePerceptionPosition> positions, const PerceptionFilteringPolicy &filtering,
        const std::span<const AgentRuntimeState> agents) {
        using Publication = Result<PerceptionGroupPublication>;
        const auto byEntity = &AiScenePerceptionPosition::entity;
        if (positions.size() > MaximumAiSceneAgents || !std::ranges::is_sorted(positions, {}, byEntity) ||
            std::ranges::adjacent_find(positions, {}, byEntity) != positions.end())
            return Publication::Failure(MakeError(AIErrors::PerceptionSpatialInvalid));
        try {
            std::vector<PerceptionSpatialListener> listeners;
            std::vector<PerceptionSpatialSource> sources;
            for (const auto &agent : agents) {
                if (!HasActiveEndpoints(agent))
                    continue;
                const auto entity = agent.record.owner;
                const auto position = std::ranges::lower_bound(positions, entity, {}, byEntity);
                if (position == positions.end() || position->entity != entity)
                    return Publication::Failure(MakeError(AIErrors::PerceptionDependencyMissing));
                AppendEndpoints(agent, position->position, listeners, sources);
            }
            auto next = spatial.Prepare(scene, revision, listeners, sources, filtering, {});
            if (next.HasError())
                return Publication::Failure(next.ErrorValue());
            return Publication::Success({&spatial, spatial.Current(), std::move(next).Value(), scene});
        } catch (const std::bad_alloc &) {
            return Publication::Failure(MakeError(AIErrors::AgentCapacityExceeded));
        }
    }

    /** @copydoc Detail::PerceptionGroupPublication::Prepare */
    Result<std::optional<Detail::PerceptionGroupPublication>> Detail::PerceptionGroupPublication::Prepare(
        PerceptionSpatialBroadphase &spatial, const std::optional<AiScenePerceptionGroupInput> &input,
        const Runtime::RuntimeSceneView &scene, const std::span<const Runtime::RuntimeEntityView> created,
        const std::span<const Runtime::EntityRef> destroyed, const std::span<const AgentRuntimeState> additions,
        const Runtime::SceneStructuralHierarchyView &hierarchy) {
        using Publication = Result<std::optional<PerceptionGroupPublication>>;
        const auto previous = spatial.Current();
        const auto retires = [destroyed](const auto &endpoint) {
            return std::ranges::find(destroyed, endpoint.entity) != destroyed.end();
        };
        const bool changes =
            std::ranges::any_of(additions, HasActiveEndpoints) ||
            (previous && (std::ranges::any_of(previous->listeners_, retires) || std::ranges::any_of(previous->sources_, retires)));
        if (!changes)
            return Publication::Success(std::nullopt);
        if (input && &input->spatial != &spatial)
            return Publication::Failure(MakeError(AIErrors::PerceptionDependencyMissing));
        if (!previous || spatial.CurrentFor(scene) != previous)
            return Publication::Failure(MakeError(AIErrors::PerceptionSpatialStale));
        if (previous->Revision() == std::numeric_limits<std::uint64_t>::max())
            return Publication::Failure(MakeError(AIErrors::PerceptionSpatialLimitExceeded));

        std::vector<Runtime::RuntimeEntityView> prospective;
        for (const auto &agent : additions) {
            if (!HasActiveEndpoints(agent))
                continue;
            const auto found = std::ranges::find(created, agent.record.owner, &Runtime::RuntimeEntityView::entity);
            if (found == created.end())
                return Publication::Failure(MakeError(AIErrors::PerceptionSpatialStale));
            prospective.push_back(*found);
        }
        auto listeners = previous->listeners_;
        auto sources = previous->sources_;
        const auto inactive = [&](const auto &endpoint) {
            return endpoint.ownerCancellation.IsCancellationRequested() || retires(endpoint);
        };
        std::erase_if(listeners, inactive);
        std::erase_if(sources, inactive);
        if (!prospective.empty()) {
            if (!input || static_cast<bool>(input->positions) == static_cast<bool>(input->positionsWithHierarchy) ||
                (input->positionsWithHierarchy && !hierarchy.find))
                return Publication::Failure(MakeError(AIErrors::PerceptionDependencyMissing));
            std::ranges::sort(prospective, {}, &Runtime::RuntimeEntityView::entity);
            const auto captured = input->positionsWithHierarchy ? input->positionsWithHierarchy(scene, prospective, hierarchy)
                                                                : input->positions(scene, prospective);
            if (captured.HasError())
                return Publication::Failure(captured.ErrorValue());
            const auto &positions = captured.Value();
            if (positions.size() != prospective.size() ||
                !std::ranges::equal(positions, prospective, {}, &AiScenePerceptionPosition::entity, &Runtime::RuntimeEntityView::entity))
                return Publication::Failure(MakeError(AIErrors::PerceptionDependencyMissing));
            for (const auto &agent : additions) {
                if (!HasActiveEndpoints(agent))
                    continue;
                const auto position = std::ranges::lower_bound(positions, agent.record.owner, {}, &AiScenePerceptionPosition::entity);
                AppendEndpoints(agent, position->position, listeners, sources);
            }
        }
        // Pure removals reuse the exact published filtering policy and require no position callback.
        const auto &filtering = input ? input->filtering : previous->Inputs().filtering;
        auto next = spatial.Prepare(scene, previous->Revision() + 1, listeners, sources, filtering, prospective);
        if (next.HasError())
            return Publication::Failure(next.ErrorValue());
        return Publication::Success(PerceptionGroupPublication{&spatial, previous, std::move(next).Value(), scene});
    }

    /** @copydoc Detail::PerceptionGroupPublication::IsCurrent */
    bool Detail::PerceptionGroupPublication::IsCurrent() const noexcept {
        return preparedScene.IsCurrent() && owner->Current() == previous;
    }

    /** @copydoc Detail::PerceptionGroupPublication::Publish */
    void Detail::PerceptionGroupPublication::Publish() noexcept {
        owner->PublishPrepared(std::move(next), preparedScene);
        previous.reset();
    }

    /** @copydoc Detail::PerceptionGroupPublication::RetireScene */
    void Detail::PerceptionGroupPublication::RetireScene() noexcept {
        if (owner->publicationScene_.SameIncarnation(preparedScene))
            owner->PublishPrepared({});
    }

    /** @copydoc Detail::PreparePerceptionSenses */
    Result<void> Detail::PreparePerceptionSenses(AiSceneRuntimeState &state, const AiScenePerceptionExecution &policy,
                                                 const std::span<const AgentRuntimeState> residents,
                                                 const std::span<AgentRuntimeState> additions,
                                                 const std::span<const std::size_t> removals) {
        if (state.activatingPerception)
            return Result<void>::Failure(MakeError(AIErrors::PerceptionDescriptorConflict));
        const PerceptionCallbackScope activating{state.activatingPerception};
        if (auto validated = ValidatePerceptionExecution(policy); validated.HasError())
            return validated;
        auto remaining = policy.workUnitsPerTick;
        for (std::size_t index = 0; policy.scheduling == AiScenePerceptionScheduling::FullPopulation && index < residents.size(); ++index) {
            const auto &agent = residents[index];
            if (!agent.sensing || std::ranges::binary_search(removals, index))
                continue;
            if (agent.sensing->workUnits > remaining)
                return Result<void>::Failure(MakeError(AIErrors::SchedulerBudgetExhausted));
            remaining -= agent.sensing->workUnits;
        }
        for (auto &agent : additions) {
            auto prepared = PrepareRecipient(policy, agent, remaining);
            if (prepared.HasError())
                return Result<void>::Failure(std::move(prepared).ErrorValue());
            agent.sensing = std::move(prepared).Value();
        }
        return Result<void>::Success();
    }

    /** @copydoc Detail::ValidatePerceptionCapacity */
    Result<void> Detail::ValidatePerceptionCapacity(const std::span<const AgentRuntimeState> residents,
                                                    const std::span<const AgentRuntimeState> additions,
                                                    const std::span<const std::size_t> removals) {
        std::size_t listeners{};
        std::size_t sources{};
        const auto count = [&](const AgentRuntimeState &agent) {
            if (agent.retired || !agent.perceptionEndpoints)
                return;
            listeners += !agent.perceptionEndpoints->listeners.empty();
            sources += !agent.perceptionEndpoints->sources.empty();
        };
        for (std::size_t index = 0; index < residents.size(); ++index)
            if (!std::ranges::binary_search(removals, index))
                count(residents[index]);
        for (const auto &agent : additions)
            count(agent);
        if (listeners > PerceptionSpatialLimits::Listeners || sources > PerceptionSpatialLimits::Sources)
            return Result<void>::Failure(MakeError(AIErrors::PerceptionSpatialLimitExceeded));
        return Result<void>::Success();
    }

    /** @copydoc AiSceneRuntime::PublishPerceptionAtSafePoint */
    Result<std::shared_ptr<const PerceptionSpatialSnapshot>> AiSceneRuntime::PublishPerceptionAtSafePoint(
        const Runtime::RuntimeSceneView &scene, const std::uint64_t revision, const std::span<const AiScenePerceptionPosition> positions,
        PerceptionSpatialBroadphase &spatial, const PerceptionFilteringPolicy &filtering) const {
        using Publication = Result<std::shared_ptr<const PerceptionSpatialSnapshot>>;
        if (auto owner = CapabilityAtSafePoint().ValidateAtSafePoint(); owner.HasError())
            return Publication::Failure(owner.ErrorValue());
        if (!scene.IsCurrent() || scene.RuntimeId() != active_->binding.scene ||
            (active_->sceneOwner && !active_->sceneOwner->SameIncarnation(scene)) ||
            (active_->perceptionSpatial && !active_->perceptionSpatial->CurrentFor(scene)))
            return Publication::Failure(MakeError(AIErrors::PerceptionSpatialStale));
        auto prepared = Detail::PerceptionGroupPublication::PrepareScene(spatial, scene, revision, positions, filtering, active_->agents);
        if (prepared.HasError())
            return Publication::Failure(prepared.ErrorValue());
        auto candidate = std::move(prepared).Value();
        candidate.Publish();
        return Publication::Success(spatial.Current());
    }

    /** @copydoc AiSceneRuntime::ActivatePerceptionAtSafePoint */
    Result<void> AiSceneRuntime::ActivatePerceptionAtSafePoint(const Runtime::RuntimeSceneView &scene,
                                                               const PerceptionSpatialBroadphase &spatial,
                                                               const AiScenePerceptionExecution &execution) {
        if (auto owner = CapabilityAtSafePoint().ValidateAtSafePoint(); owner.HasError())
            return owner;
        const auto state = active_;
        if (state->perceptionExecution || state->activatingPerception)
            return Result<void>::Failure(MakeError(AIErrors::PerceptionDescriptorConflict));
        const auto snapshot = spatial.CurrentFor(scene);
        const auto revision = state->revision;
        if (revision == std::numeric_limits<std::uint64_t>::max() || state->binding.scene != scene.RuntimeId() ||
            state->perceptionSpatial != &spatial || !snapshot || !snapshot->ReadAuthorization()->IsCurrent())
            return Result<void>::Failure(MakeError(AIErrors::PerceptionSpatialStale));
        const auto policy = execution;
        if (auto validated = ValidatePerceptionExecution(policy); validated.HasError())
            return validated;
        const PerceptionCallbackScope activating{state->activatingPerception};
        const auto current = [&] {
            return active_ == state && !state->closed && state->revision == revision && spatial.CurrentFor(scene) == snapshot &&
                   policy.generation->CanAdmit();
        };
        try {
            std::vector<std::shared_ptr<Detail::SceneAgentPerception>> staged;
            const auto count = state->agents.size();
            staged.reserve(count);
            auto remaining = policy.workUnitsPerTick;
            for (std::size_t index = 0; index < count; ++index) {
                auto recipient = PrepareRecipient(policy, state->agents[index], remaining);
                if (!current())
                    return Result<void>::Failure(MakeError(AIErrors::PerceptionSpatialStale));
                if (recipient.HasError())
                    return Result<void>::Failure(std::move(recipient).ErrorValue());
                staged.push_back(std::move(recipient).Value());
            }
            for (std::size_t index = 0; index < count; ++index)
                state->agents[index].sensing = std::move(staged[index]);
            state->perceptionExecution = policy;
            ++state->revision;
            return Result<void>::Success();
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(MakeError(AIErrors::AgentCapacityExceeded));
        }
    }

    /** @copydoc Detail::ResolveCookedPerceptionWatches */
    Result<std::vector<PerceptionListenerTypeId>> Detail::ResolveCookedPerceptionWatches(
        const CookedDecisionPlan &plan, const AiControllerPerceptionEndpoints &endpoints,
        const std::span<const DecisionWakePerceptionDependency> dependencies) {
        using Watches = Result<std::vector<PerceptionListenerTypeId>>;
        if (dependencies.size() > DecisionAssetValidationHardLimits::NodesPerAsset)
            return Watches::Failure(MakeError(AIErrors::DecisionAssetLimitExceeded));
        const auto nodes = plan.Graphs()[plan.Occurrences().front().plan].bindings->Nodes();
        try {
            std::vector<PerceptionListenerTypeId> listeners;
            listeners.reserve(std::min(dependencies.size(), endpoints.listeners.size()));
            for (const auto &dependency : dependencies) {
                if (!std::ranges::binary_search(nodes, dependency.node, {}, &DecisionPlanNode::id) ||
                    std::ranges::find(endpoints.listeners, dependency.listener) == endpoints.listeners.end())
                    return Watches::Failure(MakeError(AIErrors::DecisionAssetSchemaInvalid));
                if (std::ranges::find(listeners, dependency.listener) == listeners.end())
                    listeners.push_back(dependency.listener);
            }
            return Watches::Success(std::move(listeners));
        } catch (const std::bad_alloc &) {
            return Watches::Failure(MakeError(AIErrors::DecisionAssetStorageUnavailable));
        }
    }

    /** @copydoc AiSceneRuntime::SetCookedPerceptionWatchesAtSafePoint */
    Result<void> AiSceneRuntime::SetCookedPerceptionWatchesAtSafePoint(
        const AgentHandle handle, const std::span<const DecisionWakePerceptionDependency> dependencies) const {
        if (auto owner = CapabilityAtSafePoint().ValidateAtSafePoint(); owner.HasError())
            return owner;
        const auto *agent = Detail::FindAgent(*active_, handle);
        if (!agent || !agent->cookedPlan || !agent->perceptionEndpoints || !active_->scheduler)
            return Result<void>::Failure(MakeError(AIErrors::TaskContextInvalid));
        auto watches = Detail::ResolveCookedPerceptionWatches(*agent->cookedPlan, *agent->perceptionEndpoints, dependencies);
        if (watches.HasError())
            return Result<void>::Failure(watches.ErrorValue());
        return active_->scheduler->SetPerceptionWatches(handle, agent->cookedPlan, std::move(watches).Value());
    }

    /** @brief Runs one recipient against a single retained Scene window before publishing any Decision wake. */
    struct AiSceneRuntime::PerceptionPollWindow final {
        const AiSceneRuntime &runtime;
        const std::shared_ptr<Detail::AiSceneRuntimeState> &state;
        const Runtime::RuntimeSceneView &scene;
        const PerceptionSpatialBroadphase &spatial;
        std::shared_ptr<const PerceptionSenseGeneration> generation;
        const PerceptionEventFeed *events;
        AiWorkBudget &budget;
        std::uint64_t tick;
        std::uint64_t revision;
        bool rotating;

        [[nodiscard]] Result<void> operator()(const std::size_t index) const {
            auto &agent = state->agents[index];
            const auto admitted = agent.sensing;
            if (!admitted || admitted->suspension)
                return Result<void>::Success();
            const auto handle = agent.record.handle;
            const auto &endpoints = *agent.perceptionEndpoints;
            auto &sensing = *admitted;
            const bool hasGameplayListener = endpoints.listeners.size() > sensing.senses.size();
            const auto plan = agent.cookedPlan;
            auto *scheduler = state->scheduler.get();
            std::optional<AIPerceptionMemory> previous;
            if (scheduler && !scheduler->PerceptionWatches(handle, plan).empty())
                previous.emplace(sensing.memory);
            auto polled = PollRecipient(scene, spatial, *generation, sensing, tick, budget, rotating, hasGameplayListener);
            if (polled.HasError())
                return polled;
            if (state->closed || state != runtime.active_ || state->revision != revision)
                return Result<void>::Failure(MakeError(AIErrors::PerceptionSpatialStale));
            sensing.eventDrops = 0;
            if (events && hasGameplayListener) {
                const auto delivered = events->deliver_(events->owner_, tick, endpoints, sensing.memory);
                if (delivered.HasError())
                    return Result<void>::Failure(delivered.ErrorValue());
                sensing.eventDrops = delivered.Value();
            }
            if (previous && std::ranges::any_of(scheduler->PerceptionWatches(handle, plan), [&](const auto listener) {
                return sensing.memory.DecisionFactsChanged(*previous, listener);
            }))
                static_cast<void>(scheduler->Wake(handle, {.perception = true}));
            return Result<void>::Success();
        }
    };

    /** @copydoc AiSceneRuntime::PollPerceptionAtSensePoll */
    Result<void> AiSceneRuntime::PollPerceptionAtSensePoll(const Runtime::RuntimeSceneView &scene,
                                                           const PerceptionSpatialBroadphase &spatial, const std::uint64_t tick,
                                                           const Duration fixedStep) {
        return PollScenePerception(scene, spatial, tick, fixedStep, nullptr);
    }

    /** @copydoc AiSceneRuntime::PollPerceptionAtSensePoll */
    Result<void> AiSceneRuntime::PollPerceptionAtSensePoll(const Runtime::RuntimeSceneView &scene,
                                                           const PerceptionSpatialBroadphase &spatial, const std::uint64_t tick,
                                                           const Duration fixedStep, const PerceptionEventFeed &events) {
        return PollScenePerception(scene, spatial, tick, fixedStep, &events);
    }

    namespace {
        /** @brief Checks the committed sensing clock and preserves the outcome of a repeated tick. */
        [[nodiscard]] Result<bool> CheckPerceptionTick(const Detail::AiSceneRuntimeState &state, const std::uint64_t tick,
                                                       const Duration fixedStep, const AiScenePerceptionExecution &policy) {
            using Admission = Result<bool>;
            if (tick == 0 || tick < state.lastPerceptionTick || fixedStep.ToNanoseconds() != policy.memory.fixedStep.count())
                return Admission::Failure(MakeError(AIErrors::PerceptionMemoryInvalid));
            if (tick == state.lastPerceptionTick && state.perceptionPollFailure)
                return Admission::Failure(*state.perceptionPollFailure);
            return Admission::Success(tick != state.lastPerceptionTick);
        }
    }  // namespace

    /** @copydoc AiSceneRuntime::NeedsPerceptionPollAtSensePoll */
    Result<bool> AiSceneRuntime::NeedsPerceptionPollAtSensePoll(const Runtime::RuntimeSceneView &scene,
                                                                const PerceptionSpatialBroadphase &spatial, const std::uint64_t tick,
                                                                const Duration fixedStep) const {
        using Admission = Result<bool>;
        if (auto owner = CapabilityAtSafePoint().ValidateAtSafePoint(); owner.HasError())
            return Admission::Failure(owner.ErrorValue());
        if (active_->pollingPerception || active_->projectingPerception)
            return Admission::Failure(MakeError(AIErrors::SchedulerPhaseInvalid));
        const auto &policy = active_->perceptionExecution;
        if (!policy || !policy->generation->CanAdmit())
            return Admission::Failure(MakeError(AIErrors::RuntimeUnavailable));
        if (active_->binding.scene != scene.RuntimeId() || active_->perceptionSpatial != &spatial || !spatial.CurrentFor(scene))
            return Admission::Failure(MakeError(AIErrors::PerceptionSpatialStale));
        return CheckPerceptionTick(*active_, tick, fixedStep, *policy);
    }

    /** @copydoc AiSceneRuntime::PollScenePerception */
    Result<void> AiSceneRuntime::PollScenePerception(const Runtime::RuntimeSceneView &scene, const PerceptionSpatialBroadphase &spatial,
                                                     const std::uint64_t tick, const Duration fixedStep,
                                                     const PerceptionEventFeed *events) {
        const auto admission = NeedsPerceptionPollAtSensePoll(scene, spatial, tick, fixedStep);
        if (admission.HasError())
            return Result<void>::Failure(admission.ErrorValue());
        if (events) {
            if (events->runtime_ != this || events->spatial_ != &spatial)
                return Result<void>::Failure(MakeError(AIErrors::PerceptionEventStale));
            if (const auto valid = events->validate_(events->owner_); valid.HasError())
                return valid;
        }
        if (!admission.Value())
            return Result<void>::Success();
        const auto state = active_;
        const PerceptionCallbackScope polling{state->pollingPerception};
        const auto &policy = state->perceptionExecution;
        active_->lastPerceptionTick = tick;
        active_->perceptionPollFailure.reset();
        AiWorkBudget global{policy->workUnitsPerTick};
        const bool rotating = policy->scheduling == AiScenePerceptionScheduling::RotateUnderBudget;
        const PerceptionPollWindow poll{*this, state, scene, spatial, policy->generation, events, global, tick, state->revision, rotating};
        auto result = PollBudgetOrder(state->agents.size(), state->nextPerceptionAgent, rotating, global, poll);
        if (result.HasError())
            state->perceptionPollFailure = result.ErrorValue();
        return result;
    }

    /** @copydoc AiSceneRuntime::PublishPerceptionBlackboardsAtBlackboardSync */
    Result<void> AiSceneRuntime::PublishPerceptionBlackboardsAtBlackboardSync(const Runtime::RuntimeSceneView &scene,
                                                                              const PerceptionSpatialBroadphase &spatial,
                                                                              const std::uint64_t tick) {
        const auto capability = CapabilityAtSafePoint();
        if (const auto owner = capability.ValidateAtSafePoint(); owner.HasError())
            return owner;
        const auto state = active_;
        if (state->pollingPerception || state->projectingPerception)
            return Result<void>::Failure(MakeError(AIErrors::SchedulerPhaseInvalid));
        const PerceptionCallbackScope projecting{state->projectingPerception};
        const auto first = std::ranges::find_if(state->agents, [](const auto &agent) {
            return agent.sensing && agent.sensing->projectionCapacity != 0;
        });
        if (first == state->agents.end())
            return Result<void>::Success();
        const auto filtering = spatial.CurrentFor(scene);
        if (!filtering || state->perceptionSpatial != &spatial || tick == 0 || state->lastPerceptionTick != tick)
            return Result<void>::Failure(MakeError(AIErrors::PerceptionSpatialStale));
        if (state->perceptionPollFailure)
            return Result<void>::Failure(*state->perceptionPollFailure);
        const auto &policy = state->perceptionExecution;
        if (!policy || !policy->generation->CanAdmit())
            return Result<void>::Failure(MakeError(AIErrors::RuntimeUnavailable));
        for (auto cursor = first; cursor != state->agents.end(); ++cursor) {
            const auto &agent = *cursor;
            auto *sensing = agent.sensing.get();
            if (!sensing || sensing->projectionCapacity == 0 ||
                (sensing->projectedTick == tick && sensing->projectedSpatialRevision == filtering->Revision()))
                continue;
            auto prepared = PrepareProjectionBatch(scene, *filtering, agent, capability, tick);
            if (prepared.HasError())
                return Result<void>::Failure(prepared.ErrorValue());
            auto &&candidate = std::move(prepared).Value();
            const auto revision = state->revision;
            constexpr bool notifyAuthorizationRefresh = false;
            auto committed = capability.CommitBlackboardWrite(agent.record.handle, candidate.batch, notifyAuthorizationRefresh);
            if (committed.HasError())
                return Result<void>::Failure(committed.ErrorValue());
            const auto expectedRevision = revision + !committed.Value().Changes().empty();
            if (active_ != state || state->closed || state->revision != expectedRevision || spatial.CurrentFor(scene) != filtering)
                return Result<void>::Failure(MakeError(AIErrors::PerceptionSpatialStale));
            // A Blackboard observer may retire the provider before the next recipient is projected.
            if (!policy->generation->CanAdmit())
                return Result<void>::Failure(MakeError(AIErrors::RuntimeUnavailable));
            sensing->projectionDrops = candidate.drops;
            sensing->projectedTick = tick;
            sensing->projectedSpatialRevision = filtering->Revision();
            sensing->projectedAuthorization = filtering->ReadAuthorization();
        }
        return Result<void>::Success();
    }

    /** @copydoc AiSceneRuntime::ReadPerceptionAtSafePoint */
    Result<PerceptionMemorySnapshot> AiSceneRuntime::ReadPerceptionAtSafePoint(const Runtime::RuntimeSceneView &scene,
                                                                               const Runtime::EntityRef recipient) {
        using Snapshot = Result<PerceptionMemorySnapshot>;
        if (auto owner = CapabilityAtSafePoint().ValidateAtSafePoint(); owner.HasError())
            return Snapshot::Failure(owner.ErrorValue());
        if (active_->pollingPerception)
            return Snapshot::Failure(MakeError(AIErrors::SchedulerPhaseInvalid));
        const auto filtering = active_->perceptionSpatial ? active_->perceptionSpatial->CurrentFor(scene) : nullptr;
        if (!scene.IsCurrent() || scene.RuntimeId() != active_->binding.scene ||
            (active_->perceptionSpatial && (!filtering || !filtering->ReadAuthorization()->IsCurrent())) ||
            !scene.Get(recipient).HasValue())
            return Snapshot::Failure(MakeError(AIErrors::PerceptionSpatialStale));
        if (active_->perceptionPollFailure)
            return Snapshot::Failure(*active_->perceptionPollFailure);
        const auto &policy = active_->perceptionExecution;
        if (!policy || !policy->generation->CanAdmit())
            return Snapshot::Failure(MakeError(AIErrors::RuntimeUnavailable));
        Detail::SceneAgentPerception *sensing = nullptr;
        const auto [first, last] = active_->agentsByOwner.equal_range(recipient);
        for (auto owner = first; owner != last; ++owner) {
            const auto &agent = active_->agents[owner->second];
            if (!agent.sensing)
                continue;
            if (sensing)
                return Snapshot::Failure(MakeError(AIErrors::HandleInvalid));
            sensing = agent.sensing.get();
        }
        if (!sensing)
            return Snapshot::Failure(MakeError(AIErrors::RuntimeUnavailable));
        if (sensing->suspension)
            return Snapshot::Failure(*sensing->suspension);
        auto current = scene;
        const auto remembered = sensing->memory.Inspect(active_->lastPerceptionTick, {&current, ViewSourceAlive});
        if (remembered.HasError() || !filtering)
            return remembered;
        const auto &memory = remembered.Value();
        PerceptionMemorySnapshot visible;
        for (const auto &record : std::span{memory.entries}.first(memory.count))
            if (AllowsRecord(*filtering, recipient, record))
                visible.entries[visible.count++] = record;
        return Snapshot::Success(std::move(visible));
    }

    /** @copydoc AiSceneRuntime::CaptureQueryPerceptionAtSafePoint */
    Result<PerceptionQueryInput> AiSceneRuntime::CaptureQueryPerceptionAtSafePoint(const Runtime::RuntimeSceneView &scene,
                                                                                   const AgentHandle handle) const {
        using Captured = Result<PerceptionQueryInput>;
        if (const auto owner = CapabilityAtSafePoint().ValidateAtSafePoint(); owner.HasError())
            return Captured::Failure(owner.ErrorValue());
        if (active_->pollingPerception)
            return Captured::Failure(MakeError(AIErrors::SchedulerPhaseInvalid));
        if (!scene.IsCurrent() || scene.RuntimeId() != active_->binding.scene)
            return Captured::Failure(MakeError(AIErrors::PerceptionSpatialStale));
        const auto *agent = Detail::FindAgent(*active_, handle);
        const auto &policy = active_->perceptionExecution;
        if (!agent || !agent->sensing || !policy || !policy->generation->CanAdmit() || !active_->perceptionSpatial)
            return Captured::Failure(MakeError(AIErrors::RuntimeUnavailable));
        if (active_->perceptionPollFailure)
            return Captured::Failure(*active_->perceptionPollFailure);
        if (agent->sensing->suspension)
            return Captured::Failure(*agent->sensing->suspension);
        const auto filtering = active_->perceptionSpatial->CurrentFor(scene);
        if (!filtering || !filtering->ReadAuthorization()->IsCurrent() || scene.Get(agent->record.owner).HasError())
            return Captured::Failure(MakeError(AIErrors::PerceptionSpatialStale));

        auto view = scene;
        auto memory = agent->sensing->memory.Inspect(active_->lastPerceptionTick, {&view, ViewSourceAlive});
        if (memory.HasError())
            return Captured::Failure(std::move(memory).ErrorValue());
        PerceptionQueryInput input{.scene = scene,
                                   .agent = handle,
                                   .spatialRevision = filtering->Revision(),
                                   .authorization = filtering->ReadPolicyAuthorization(),
                                   .provider = policy->generation};
        for (const auto &record : std::span{memory.Value().entries}.first(memory.Value().count))
            if (AllowsRecord(*filtering, agent->record.owner, record))
                input.memory.entries[input.memory.count++] = record;
        return Captured::Success(std::move(input));
    }

    /** @copydoc ProjectPerceptionSource */
    PerceptionSourceRef ProjectPerceptionSource(const Runtime::EntityRef entity) noexcept {
        return {.sceneIncarnation = entity.runtime.value, .slot = entity.entity.index, .generation = entity.entity.generation};
    }

    /** @copydoc PerceptionSceneLiveness */
    PerceptionSourceLiveness PerceptionSceneLiveness(Runtime::RuntimeScene &scene) noexcept {
        return {.context = &scene, .isAlive = SceneSourceAlive};
    }

    /** @copydoc PerceptionPublication::PrepareAtSafePoint */
    Result<PerceptionPublication> PerceptionPublication::PrepareAtSafePoint(const Runtime::RuntimeSceneView &scene,
                                                                            const Runtime::EntityRef listener,
                                                                            const BlackboardInstance &blackboard,
                                                                            const PerceptionBlackboardProjection projection) {
        if (!scene.IsCurrent() || scene.Get(listener).HasError() || !blackboard.IsActive())
            return Result<PerceptionPublication>::Failure(MakeError(AIErrors::PerceptionSpatialStale));
        auto schema = blackboard.SchemaAtSafePoint();
        const auto capacity = projection.Validate(*schema);
        if (capacity.HasError())
            return Result<PerceptionPublication>::Failure(capacity.ErrorValue());
        return Result<PerceptionPublication>::Success({scene, listener, blackboard, std::move(schema), projection, capacity.Value()});
    }

    /** @copydoc PerceptionPublication::PerceptionPublication */
    PerceptionPublication::PerceptionPublication(const Runtime::RuntimeSceneView &scene, const Runtime::EntityRef listener,
                                                 const BlackboardInstance &blackboard, std::shared_ptr<const BlackboardSchema> schema,
                                                 const PerceptionBlackboardProjection projection, const std::size_t capacity) noexcept
        : scene_(scene), listener_(listener), binding_(blackboard.Binding()), boardGeneration_(blackboard.generationActive_),
          schema_(std::move(schema)), projection_(projection), capacity_(capacity) {}

    /** @copydoc PerceptionPublication::MatchesBinding */
    bool PerceptionPublication::MatchesBinding(const Runtime::RuntimeSceneView &scene, const BlackboardInstance &blackboard) const {
        return scene_.SameIncarnation(scene) && scene.Get(listener_).HasValue() && blackboard.IsActive() &&
               blackboard.Binding() == binding_ && boardGeneration_.lock() == blackboard.generationActive_ &&
               blackboard.SchemaAtSafePoint() == schema_;
    }

    /** @copydoc PerceptionPublication::PublishAtBlackboardSync */
    Result<PerceptionPublicationSnapshot> PerceptionPublication::PublishAtBlackboardSync(Runtime::RuntimeScene &scene,
                                                                                         const PerceptionSpatialBroadphase &filtering,
                                                                                         AIPerceptionMemory &memory,
                                                                                         BlackboardInstance &blackboard,
                                                                                         const std::uint64_t simulationTick) {
        using PublicationResult = Result<PerceptionPublicationSnapshot>;
        const auto view = scene.View();
        const auto spatial = filtering.CurrentFor(view);
        if (!spatial || !MatchesBinding(view, blackboard) || memory.SceneIncarnation() != view.RuntimeId().value ||
            binding_.agent != memory.Agent())
            return PublicationResult::Failure(MakeError(AIErrors::PerceptionSpatialStale));
        if (current_ && (simulationTick < current_->simulationTick || current_->revision == std::numeric_limits<std::uint64_t>::max()))
            return PublicationResult::Failure(MakeError(AIErrors::PerceptionSpatialInvalid));
        if (current_ && filtering_ == spatial && simulationTick == current_->simulationTick)
            return Current(view, filtering, blackboard);
        auto createdBatch = blackboard.BeginWriteBatch();
        if (createdBatch.HasError())
            return PublicationResult::Failure(createdBatch.ErrorValue());
        const auto remembered = memory.Snapshot(simulationTick, PerceptionSceneLiveness(scene));
        if (remembered.HasError())
            return PublicationResult::Failure(remembered.ErrorValue());
        const PerceptionPublicationSnapshot identity{.agent = memory.Agent(),
                                                     .listener = listener_,
                                                     .revision = current_ ? current_->revision + 1 : 1,
                                                     .spatialRevision = spatial->Revision(),
                                                     .simulationTick = simulationTick};
        auto next = BuildProjection(*spatial, remembered.Value(), identity, capacity_);
        if (next.admittedCount > capacity_) {
            rejectedByCapacity_ = next.admittedCount;
            return PublicationResult::Failure(MakeError(AIErrors::PerceptionDescriptorLimitExceeded));
        }
        auto batch = std::move(createdBatch).Value();
        if (const auto staged = next.Stage(batch, projection_, spatial->ReadAuthorization()); staged.HasError())
            return PublicationResult::Failure(staged.ErrorValue());
        const auto committed = blackboard.CommitAtBlackboardSync(std::move(batch));
        if (committed.HasError())
            return PublicationResult::Failure(committed.ErrorValue());
        // Blackboard observers can replace the policy or retire its endpoints before the commit returns.
        if (filtering.CurrentFor(view) != spatial || !spatial->ReadAuthorization()->IsCurrent() || !MatchesBinding(view, blackboard) ||
            blackboard.RevisionAtSafePoint() != committed.Value().revision || !ProjectionStillAllowed(view, *spatial, next.snapshot))
            return PublicationResult::Failure(MakeError(AIErrors::PerceptionSpatialStale));
        next.snapshot.blackboardRevision = committed.Value().revision;
        filtering_ = spatial;
        current_ = next.snapshot;
        rejectedByCapacity_ = 0;
        return PublicationResult::Success(next.snapshot);
    }

    /** @copydoc PerceptionPublication::Current */
    Result<PerceptionPublicationSnapshot> PerceptionPublication::Current(const Runtime::RuntimeSceneView &scene,
                                                                         const PerceptionSpatialBroadphase &filtering,
                                                                         const BlackboardInstance &blackboard) const {
        if (!current_ || filtering.CurrentFor(scene) != filtering_ || !MatchesBinding(scene, blackboard))
            return Result<PerceptionPublicationSnapshot>::Failure(MakeError(AIErrors::PerceptionSpatialStale));
        if (blackboard.RevisionAtSafePoint() != current_->blackboardRevision || !ProjectionStillAllowed(scene, *filtering_, *current_))
            return Result<PerceptionPublicationSnapshot>::Failure(MakeError(AIErrors::PerceptionSpatialStale));
        return Result<PerceptionPublicationSnapshot>::Success(*current_);
    }

    /** @copydoc PerceptionPublication::Reset */
    void PerceptionPublication::Reset() noexcept {
        current_.reset();
        filtering_.reset();
        rejectedByCapacity_ = 0;
    }
}  // namespace Horo::AI
