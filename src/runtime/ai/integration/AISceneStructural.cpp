#include "AISceneRuntimeDetail.h"
#include "Horo/AI/AIErrors.h"
#include "Horo/AI/AIScenePerceptionSource.h"
#include "Horo/AI/AiReducedPopulation.h"
#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"

#include <algorithm>
#include <limits>
#include <new>
#include <ranges>
#include <utility>

namespace Horo::AI::Detail {
    /** @copydoc AiSceneRuntimeState::RetirePerceptionSources */
    void AiSceneRuntimeState::RetirePerceptionSources(const std::span<const PerceptionSourceRef> sources) noexcept {
        for (auto &agent : agents) {
            if (!agent.sensing)
                continue;
            auto &memory = agent.sensing->memory;
            const auto handle = agent.record.handle;
            const auto watches =
                scheduler ? scheduler->PerceptionWatches(handle, agent.cookedPlan) : std::span<const PerceptionListenerTypeId>{};
            if (watches.empty()) {
                memory.ForgetRetiredSources(sources);
                continue;
            }
            const auto previous = memory;
            memory.ForgetRetiredSources(sources);
            if (std::ranges::any_of(watches, [&](const auto listener) {
                return memory.DecisionFactsChanged(previous, listener);
            }))
                static_cast<void>(scheduler->Wake(handle, {.perception = true}));
        }
    }

    /** @brief Keeps structural reads on the participant's original manifest and the transaction's initial revision. */
    class ReducedPopulationFence final {
    public:
        ReducedPopulationFence(const std::shared_ptr<AiReducedPopulation> &population,
                               const std::weak_ptr<AiReducedPopulation::State> &manifest)
            : population_(population), manifest_(manifest), revision_(population->OwnerRevision()) {}

        /** @brief A callback can replace the shared wrapper or publish a competing transition. */
        [[nodiscard]] bool IsCurrent() const noexcept {
            return revision_ != 0 && population_->state_ == manifest_.lock() && population_->OwnerRevision() == revision_;
        }

    private:
        std::shared_ptr<const AiReducedPopulation> population_;
        std::weak_ptr<AiReducedPopulation::State> manifest_;
        std::uint64_t revision_;
    };

    namespace {
        /** @brief Rejects stale publication without changing the active AI population. */
        template <typename T> Result<T> Failure(const char *message) {
            return Result<T>::Failure(MakeError(AIErrors::SceneActivationInvalid, message));
        }

        /** @brief Checks the live Scene borrow against the authored owner when activation supplied one. */
        [[nodiscard]] bool OwnsCurrentScene(const AiSceneRuntimeState &state, const Runtime::RuntimeSceneView &scene) noexcept {
            return scene.IsCurrent() && state.binding.scene == scene.RuntimeId() &&
                   (!state.sceneOwner || state.sceneOwner->SameIncarnation(scene));
        }

        /** @brief Checks whether this slot can issue another exact agent generation when retired. */
        [[nodiscard]] bool CanRecycleSlot(const AgentRuntimeState &agent) noexcept {
            return agent.record.handle.slot.generation < std::numeric_limits<std::uint32_t>::max();
        }

        using ReducedPositionSource = std::function<Result<Math::WorldCoordinate64>(const Runtime::RuntimeSceneView &, Runtime::EntityRef)>;

        /** @brief Detached additions and preallocated indexes; existing tasks never move during preparation. */
        class StructuralCandidate final : public Runtime::SceneStructuralCandidate {
        public:
            StructuralCandidate() = default;
            StructuralCandidate(const StructuralCandidate &) = delete;
            StructuralCandidate &operator=(const StructuralCandidate &) = delete;

            std::shared_ptr<AiSceneRuntimeState> state;
            Runtime::RuntimeSceneView scene;
            std::uint64_t revision{};
            std::uint64_t lastAgentIdentity{};
            std::uint32_t nextTaskSlot{};
            std::vector<Runtime::SceneAgentIdentityProjection> identities;
            std::vector<AgentRuntimeState> additions;
            std::vector<Horo::Handle<AgentHandleTag>> slots;
            std::vector<std::size_t> removals;
            std::vector<AgentRuntimeState> retired;
            std::vector<AgentRuntimeState> tombstones;
            decltype(AiSceneRuntimeState::agentsByOwner) owners;
            std::optional<PerceptionGroupPublication> perception;
            std::vector<PerceptionSourceRef> retiredPerceptionSources;
            AiTaskScheduler *scheduler{};
            std::unique_ptr<AiTaskScheduler::PopulationChange> decisions;
            std::optional<ReducedPopulationFence> reducedFence;
            std::optional<AiReducedPopulation::Transition> reducedTransition;
            bool published{};

            ~StructuralCandidate() override {
                for (auto &agent : additions)
                    CancelOwnedWork(agent);
                for (auto &agent : retired)
                    CancelOwnedWork(agent);
            }

            std::span<const Runtime::SceneAgentIdentityProjection> AgentIdentities() const noexcept override {
                return identities;
            }

            /** @brief Host callbacks can retire the Scene or change the resident slots used by staged removals. */
            Result<void> ValidateOwner() const {
                if (!state || state->closed || state->revision != revision || !OwnsCurrentScene(*state, scene))
                    return Failure<void>("The staged AI group lost its exact owner or Scene publication.");
                if (reducedFence && !reducedFence->IsCurrent())
                    return Failure<void>("The staged AI group lost its reduced population publication.");
                return Result<void>::Success();
            }

            Result<void> ValidatePublication() const override {
                if (auto owner = ValidateOwner(); owner.HasError())
                    return owner;
                if (state->scheduler.get() != scheduler)
                    return Failure<void>("The staged AI group lost its decision scheduler.");
                if (perception && !perception->IsCurrent())
                    return Result<void>::Failure(MakeError(AIErrors::PerceptionSpatialStale));
                if (!additions.empty() && state->perceptionExecution && !state->perceptionExecution->generation->CanAdmit())
                    return Result<void>::Failure(MakeError(AIErrors::RuntimeUnavailable));
                if (auto current = ValidateCurrentCookedDecisions(additions); current.HasError())
                    return current;
                if (reducedTransition)
                    if (auto current = reducedTransition->ValidatePublication(); current.HasError())
                        return current;
                return decisions ? decisions->ValidatePublication() : Result<void>::Success();
            }

            void Publish() noexcept override {
                if (published)
                    return;
                // Every vector/index has its final capacity before the aggregate publication fence.
                for (std::size_t removed = 0; removed < removals.size(); ++removed) {
                    const auto index = removals[removed];
                    retired.push_back(std::move(state->agents[index]));
                    // Cancellation only signals owned tokens here. Executor callbacks and storage teardown run after publication.
                    retired.back().cancellation.RequestCancellation();
                    state->agents[index] = std::move(tombstones[removed]);
                }
                for (std::size_t index = 0; index < additions.size(); ++index) {
                    const auto destination = slots[index].index;
                    if (destination == state->agents.size())
                        state->agents.push_back(std::move(additions[index]));
                    else
                        state->agents[destination] = std::move(additions[index]);
                }
                additions.clear();
                state->agentsByOwner.swap(owners);
                if (!retiredPerceptionSources.empty())
                    state->RetirePerceptionSources(retiredPerceptionSources);
                if (decisions)
                    decisions->Publish();
                if (reducedTransition)
                    HORO_INVARIANT(reducedTransition->Publish().HasValue());
                state->lastAgentIdentity = lastAgentIdentity;
                state->nextTaskSlot = nextTaskSlot;
                ++state->revision;
                if (auto &pending = state->decisionReplay; pending && pending->replay && pending->evaluationStarted)
                    pending->resourcePublicationChanged = true;
                if (perception)
                    perception->Publish();
                published = true;
            }

            Result<void> AfterPublication() override {
                // Cancellation/blackboard observer teardown is deferred until every owner and Scene is visible.
                if (decisions)
                    decisions->FinishRetirements();
                for (auto &agent : retired)
                    CancelOwnedWork(agent);
                retired.clear();
                return Result<void>::Success();
            }
        };

        /** @brief Prepares reduced ownership changes from the same admitted AI additions and exact Scene retirements. */
        Result<void> PrepareReducedTransfer(StructuralCandidate &candidate, const AiReducedPopulation &population,
                                            const ReducedPositionSource &positions, const std::size_t limit) {
            for (const auto &identity : candidate.identities)
                if (population.Tracks(identity.resolved))
                    return Failure<void>("A generated prefab AI identity conflicts with the reduced population manifest.");
            std::vector<AgentId> promotions;
            for (const auto &addition : candidate.additions) {
                const auto &record = addition.record;
                if (!population.Tracks(record.agent.agent))
                    continue;
                if (record.state != AiAgentActivationState::Active || !record.controller || !record.hasBlackboard)
                    return Failure<void>("A reduced agent requires an active canonical controller and Blackboard.");
                promotions.push_back(record.agent.agent);
            }
            std::ranges::sort(promotions);
            std::vector<std::size_t> retiring;
            for (const auto index : candidate.removals) {
                const auto &record = candidate.state->agents[index].record;
                const auto identity = record.agent.agent;
                if (!population.Tracks(identity))
                    continue;
                const auto replacement = std::ranges::lower_bound(promotions, identity);
                if (replacement != promotions.end() && *replacement == identity) {
                    promotions.erase(replacement);
                    continue;
                }
                if (retiring.size() == limit)
                    return Result<void>::Failure(MakeError(AIErrors::TaskCapacityExceeded));
                retiring.push_back(index);
            }
            // Same-identity replacements do not consume transfers. Count the net batch before any host callback.
            if (promotions.size() > limit - retiring.size())
                return Result<void>::Failure(MakeError(AIErrors::TaskCapacityExceeded));
            if (promotions.empty() && retiring.empty())
                return Result<void>::Success();
            std::vector<AiReducedAgent> demotions;
            demotions.reserve(retiring.size());
            for (const auto index : retiring) {
                const auto &record = candidate.state->agents[index].record;
                const auto identity = record.agent.agent;
                const auto position = positions(candidate.scene, record.owner);
                if (position.HasError())
                    return Result<void>::Failure(position.ErrorValue());
                if (auto owner = candidate.ValidateOwner(); owner.HasError())
                    return owner;
                demotions.push_back({identity, position.Value().Millimeters()});
            }
            std::ranges::sort(demotions, {}, &AiReducedAgent::agent);
            auto prepared = population.PrepareTransition(promotions, demotions);
            if (prepared.HasError())
                return Result<void>::Failure(prepared.ErrorValue());
            candidate.reducedTransition.emplace(std::move(prepared).Value());
            return Result<void>::Success();
        }
    }  // namespace

    /** @brief Explicit runtime borrow resolved at preparation, allowing registration before initial Scene activation. */
    class AiSceneStructuralParticipant final : public Runtime::SceneStructuralParticipant {
    public:
        AiSceneStructuralParticipant(AiSceneRuntime &runtime, const std::span<const AiControllerDescriptor> descriptors,
                                     std::optional<AiScenePerceptionGroupInput> perception,
                                     std::shared_ptr<AiReducedPopulation> reduced = {}, ReducedPositionSource positions = {})
            : runtime_(&runtime), descriptors_(descriptors.begin(), descriptors.end()), perception_(std::move(perception)),
              reduced_(std::move(reduced)), positions_(std::move(positions)) {
            if (reduced_)
                manifest_ = reduced_->state_;
        }

        Runtime::SceneStructuralOwner Owner() const noexcept override {
            return Runtime::SceneStructuralOwner::AI;
        }

        Runtime::SceneStructuralPreparationPhase PreparationPhase() const noexcept override {
            return Runtime::SceneStructuralPreparationPhase::Identity;
        }

        Result<std::unique_ptr<Runtime::SceneStructuralCandidate>> Prepare(const Runtime::RuntimeSceneView &scene,
                                                                           const std::span<const Runtime::RuntimeEntityView> created,
                                                                           const std::span<const Runtime::EntityRef> destroyed) override {
            return PrepareWithHierarchy(scene, created, destroyed, {});
        }

        Result<std::unique_ptr<Runtime::SceneStructuralCandidate>> PrepareWithHierarchy(
            const Runtime::RuntimeSceneView &scene, std::span<const Runtime::RuntimeEntityView> created,
            std::span<const Runtime::EntityRef> destroyed, const Runtime::SceneStructuralHierarchyView &hierarchy) override {
            if (runtime_->shutdown_ || !runtime_->active_ || runtime_->active_->closed || !OwnsCurrentScene(*runtime_->active_, scene))
                return Failure<std::unique_ptr<Runtime::SceneStructuralCandidate>>(
                    "AI structural admission requires the active Scene owner.");
            try {
                return PrepareOwned(scene, created, destroyed, hierarchy);
            } catch (const std::bad_alloc &) {
                return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(
                    MakeError(AIErrors::AgentCapacityExceeded, "AI structural preparation could not allocate bounded staging storage."));
            }
        }

    private:
        Result<std::unique_ptr<Runtime::SceneStructuralCandidate>> PrepareOwned(const Runtime::RuntimeSceneView &scene,
                                                                                const std::span<const Runtime::RuntimeEntityView> created,
                                                                                const std::span<const Runtime::EntityRef> destroyed,
                                                                                const Runtime::SceneStructuralHierarchyView &hierarchy) {
            auto candidate = std::make_unique<StructuralCandidate>();
            candidate->state = runtime_->active_;
            candidate->scene = scene;
            candidate->revision = candidate->state->revision;
            if (candidate->revision == std::numeric_limits<std::uint64_t>::max())
                return Failure<std::unique_ptr<Runtime::SceneStructuralCandidate>>("AI structural mutation revision is exhausted.");

            if (reduced_) {
                candidate->reducedFence.emplace(reduced_, manifest_);
                if (auto owner = candidate->ValidateOwner(); owner.HasError())
                    return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(owner.ErrorValue());
            }
            auto &state = *candidate->state;
            const auto catalog = state.controllerCatalog;
            if (catalog && (!descriptors_.empty() || perception_ || reduced_))
                return Failure<std::unique_ptr<Runtime::SceneStructuralCandidate>>(
                    "Use the owned controller catalog for structural activation.");
            CollectRetirements(*candidate, destroyed);
            auto agents = ProjectAgents(created);
            if (auto reserved = ReserveIdentities(*candidate, agents, created); reserved.HasError())
                return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(reserved.ErrorValue());
            const auto appended = ReserveSlots(*candidate, agents);
            if (appended.HasError())
                return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(appended.ErrorValue());
            const auto descriptors =
                catalog ? std::span<const AiControllerDescriptor>{*catalog} : std::span<const AiControllerDescriptor>{descriptors_};
            auto prepared = PrepareStructuralAgents(state.binding, agents, descriptors, runtime_->settings_, candidate->slots);
            if (prepared.HasError())
                return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(prepared.ErrorValue());
            candidate->additions = std::move(prepared).Value();
            if (reduced_)
                if (auto transfer = PrepareReducedTransfer(*candidate, *reduced_, positions_, reduced_->TransitionLimit());
                    transfer.HasError())
                    return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(transfer.ErrorValue());
            if (auto preparedSenses = PreparePerception(*candidate, created, destroyed, hierarchy); preparedSenses.HasError())
                return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(preparedSenses.ErrorValue());
            if (auto staged = PrepareDecisionPopulation(*candidate); staged.HasError())
                return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(staged.ErrorValue());
            PreparePublicationStorage(*candidate, agents, appended.Value());
            return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Success(std::move(candidate));
        }

        static void CollectRetirements(StructuralCandidate &candidate, std::span<const Runtime::EntityRef> destroyed) {
            const auto &state = *candidate.state;
            if (state.perceptionExecution && !destroyed.empty()) {
                candidate.retiredPerceptionSources.reserve(destroyed.size());
                for (const auto entity : destroyed)
                    candidate.retiredPerceptionSources.push_back(ProjectPerceptionSource(entity));
                std::ranges::sort(candidate.retiredPerceptionSources);
            }
            // Keep removals sorted by slot for binary searches during reservation and publication.
            for (std::size_t index = 0; index < state.agents.size(); ++index) {
                const auto &agent = state.agents[index];
                if (!agent.retired && std::ranges::find(destroyed, agent.record.owner) != destroyed.end())
                    candidate.removals.push_back(index);
            }
        }

        /** @brief Recycle only retiring generations and return the extra storage needed for publication. */
        Result<std::size_t> ReserveSlots(StructuralCandidate &candidate, std::span<const AiSceneAgentDescriptor> agents) const {
            const auto &state = *candidate.state;
            // Reuse only retired slots with a fresh generation. Exhausted generations remain permanent tombstones.
            for (std::size_t index = 0; index < state.agents.size() && candidate.slots.size() < agents.size(); ++index) {
                const auto &agent = state.agents[index];
                if ((agent.retired || std::ranges::binary_search(candidate.removals, index)) && CanRecycleSlot(agent))
                    candidate.slots.push_back({static_cast<std::uint32_t>(index), agent.record.handle.slot.generation + 1});
            }
            const auto appended = agents.size() - candidate.slots.size();
            if (appended > runtime_->settings_.maximumAgents - state.agents.size())
                return Result<std::size_t>::Failure(MakeError(AIErrors::AgentCapacityExceeded));
            for (std::size_t index = 0; index < appended; ++index)
                candidate.slots.push_back({static_cast<std::uint32_t>(state.agents.size() + index), 1});
            if (ConflictsWithResident(candidate, agents))
                return Failure<std::size_t>("AI group conflicts with a resident agent identity.");
            return Result<std::size_t>::Success(appended);
        }

        static bool ConflictsWithResident(const StructuralCandidate &candidate, std::span<const AiSceneAgentDescriptor> agents) {
            if (agents.empty())
                return false;
            const auto &residents = candidate.state->agents;
            for (std::size_t index = 0; index < residents.size(); ++index) {
                const auto &resident = residents[index];
                if (resident.retired || std::ranges::binary_search(candidate.removals, index))
                    continue;
                const auto matches = [&](const AiSceneAgentDescriptor &input) {
                    return resident.record.owner == input.owner || resident.record.agent.agent == input.agent.agent;
                };
                if (std::ranges::any_of(agents, matches))
                    return true;
            }
            return false;
        }

        Result<void> PreparePerception(StructuralCandidate &candidate, std::span<const Runtime::RuntimeEntityView> created,
                                       std::span<const Runtime::EntityRef> destroyed,
                                       const Runtime::SceneStructuralHierarchyView &hierarchy) {
            auto &state = *candidate.state;
            if (auto capacity = ValidatePerceptionCapacity(state.agents, candidate.additions, candidate.removals); capacity.HasError())
                return Result<void>::Failure(capacity.ErrorValue());
            if (state.perceptionSpatial || perception_) {
                auto &spatial = state.perceptionSpatial ? *state.perceptionSpatial : perception_->spatial;
                auto preparedPerception = PerceptionGroupPublication::Prepare(spatial, perception_, candidate.scene, created, destroyed,
                                                                              candidate.additions, hierarchy);
                if (preparedPerception.HasError())
                    return Result<void>::Failure(preparedPerception.ErrorValue());
                if (auto owner = candidate.ValidateOwner(); owner.HasError())
                    return Result<void>::Failure(owner.ErrorValue());
                candidate.perception = std::move(preparedPerception).Value();
            }
            if (state.perceptionExecution && !candidate.additions.empty()) {
                if (!perception_ || &perception_->spatial != state.perceptionSpatial)
                    return Result<void>::Failure(MakeError(AIErrors::PerceptionDependencyMissing));
                auto senses =
                    PreparePerceptionSenses(state, *state.perceptionExecution, state.agents, candidate.additions, candidate.removals);
                if (senses.HasError())
                    return Result<void>::Failure(senses.ErrorValue());
            }
            return Result<void>::Success();
        }

        /** @brief Stages new executions and exact retirements before the same Scene publication fence. */
        Result<void> PrepareDecisionPopulation(StructuralCandidate &candidate) const {
            const auto &state = *candidate.state;
            candidate.scheduler = state.scheduler.get();
            candidate.nextTaskSlot = state.nextTaskSlot;
            auto additions = runtime_->PrepareCookedDecisionRegistrations(candidate.state, candidate.additions, candidate.nextTaskSlot);
            if (additions.HasError())
                return Result<void>::Failure(additions.ErrorValue());
            if (auto owner = candidate.ValidateOwner(); owner.HasError())
                return owner;
            if (!candidate.scheduler)
                return additions.Value().empty() ? Result<void>::Success() : Result<void>::Failure(MakeError(AIErrors::RuntimeUnavailable));
            if (additions.Value().empty() && candidate.removals.empty())
                return Result<void>::Success();

            std::vector<AgentHandle> removals;
            removals.reserve(candidate.removals.size());
            for (const auto index : candidate.removals)
                removals.push_back(state.agents[index].record.handle);
            auto staged = candidate.scheduler->PreparePopulationChange(additions.Value(), removals);
            if (staged.HasError())
                return Result<void>::Failure(staged.ErrorValue());
            candidate.decisions = std::move(staged).Value();
            return Result<void>::Success();
        }

        /** @brief Recognizes exact new prefab admission without rewriting ordinary authored Scene identities. */
        static bool IsPrefabAgent(const Runtime::RuntimeEntityView &entity) {
            return entity.components && entity.components->aiAgent && !entity.groupSpawnLineage.empty() &&
                   std::ranges::any_of(entity.groupAssets, [&](const auto &asset) {
                return asset.metadata.id == entity.groupSpawnLineage.back() && asset.metadata.expectedType.Value() == "core.prefab" &&
                       !asset.artifact.Bytes().empty();
            });
        }

        /** @brief Reserves detached logical IDs; rollback does not advance the published owner's high-water. */
        Result<void> ReserveIdentities(StructuralCandidate &candidate, std::span<AiSceneAgentDescriptor> agents,
                                       const std::span<const Runtime::RuntimeEntityView> created) const {
            candidate.lastAgentIdentity = candidate.state->lastAgentIdentity;
            // Ordinary authored IDs retain their established identity and reserve their domain before any prefab allocation.
            for (const auto &agent : agents) {
                const auto entity = std::ranges::find(created, agent.owner, &Runtime::RuntimeEntityView::entity);
                if (entity == created.end())
                    return Failure<void>("AI identity input has no exact candidate entity.");
                if (!IsPrefabAgent(*entity))
                    candidate.lastAgentIdentity = std::max(candidate.lastAgentIdentity, agent.agent.agent.Value());
            }
            candidate.identities.reserve(agents.size());
            for (auto &agent : agents) {
                if (const auto entity = std::ranges::find(created, agent.owner, &Runtime::RuntimeEntityView::entity);
                    !IsPrefabAgent(*entity))
                    continue;
                if (!agent.agent.agent.IsValid() || candidate.lastAgentIdentity == std::numeric_limits<std::uint64_t>::max())
                    return Failure<void>("Prefab AI identity reservation is invalid or exhausted.");
                const auto available = reduced_ ? reduced_->NextUntrackedIdentity(candidate.lastAgentIdentity)
                                                : std::optional{candidate.lastAgentIdentity + 1};
                if (!available)
                    return Failure<void>("Prefab AI identity reservation is exhausted by the reduced population manifest.");
                const auto original = agent.agent.agent;
                candidate.lastAgentIdentity = *available;
                agent.agent.agent = AgentId::Create(*available).Value();
                candidate.identities.emplace_back(agent.owner, original, agent.agent.agent);
            }
            return Result<void>::Success();
        }

        /** @brief Copies only typed AI projections into detached agent descriptors. */
        static std::vector<AiSceneAgentDescriptor> ProjectAgents(const std::span<const Runtime::RuntimeEntityView> created) {
            std::vector<AiSceneAgentDescriptor> agents;
            agents.reserve(created.size());
            for (const auto &entity : created) {
                if (!entity.components || (!entity.components->aiAgent && !entity.components->aiController))
                    continue;
                agents.push_back({.owner = entity.entity,
                                  .agent = entity.components->aiAgent.value_or(AiAgentComponent{}),
                                  .controller = entity.components->aiController});
            }
            return agents;
        }

        /** @brief Reserves final indexes and teardown storage while resident task ownership is unchanged. */
        static void PreparePublicationStorage(StructuralCandidate &candidate, const std::span<const AiSceneAgentDescriptor> agents,
                                              const std::size_t appended) {
            auto &state = *candidate.state;
            candidate.retired.reserve(candidate.removals.size());
            candidate.tombstones.reserve(candidate.removals.size());
            for (const auto index : candidate.removals) {
                AgentRuntimeState tombstone;
                tombstone.record.handle = state.agents[index].record.handle;
                tombstone.retired = true;
                candidate.tombstones.push_back(std::move(tombstone));
            }
            candidate.owners.reserve(state.agentsByOwner.size() + agents.size());
            for (const auto &[owner, index] : state.agentsByOwner)
                if (!state.agents[index].retired && !std::ranges::binary_search(candidate.removals, index))
                    candidate.owners.emplace(owner, index);
            for (std::size_t index = 0; index < agents.size(); ++index)
                candidate.owners.emplace(agents[index].owner, candidate.slots[index].index);
            state.agents.reserve(state.agents.size() + appended);
        }

        AiSceneRuntime *runtime_;
        std::vector<AiControllerDescriptor> descriptors_;
        std::optional<AiScenePerceptionGroupInput> perception_;
        std::shared_ptr<AiReducedPopulation> reduced_;
        std::weak_ptr<AiReducedPopulation::State> manifest_;
        ReducedPositionSource positions_;
    };

    /** @copydoc MakeStructuralParticipant */
    std::unique_ptr<Runtime::SceneStructuralParticipant> MakeStructuralParticipant(
        AiSceneRuntime &runtime, const std::span<const AiControllerDescriptor> descriptors,
        std::optional<AiScenePerceptionGroupInput> perception) {
        return std::make_unique<AiSceneStructuralParticipant>(runtime, descriptors, std::move(perception));
    }
}  // namespace Horo::AI::Detail

namespace Horo::AI {
    /** @copydoc AiSceneRuntime::LimitStructuralAdditionsAtSafePoint */
    Result<std::size_t> AiSceneRuntime::LimitStructuralAdditionsAtSafePoint(const std::size_t requested) const {
        using Count = Result<std::size_t>;
        if (const auto owner = CapabilityAtSafePoint().ValidateAtSafePoint(); owner.HasError())
            return Count::Failure(owner.ErrorValue());
        const auto &slots = active_->agents;
        auto capacity = std::min(requested, settings_.maximumAgents - slots.size());
        for (const auto &slot : slots) {
            if (capacity == requested)
                break;
            if (slot.retired && Detail::CanRecycleSlot(slot))
                ++capacity;
        }
        return Count::Success(capacity);
    }

    /** @copydoc AiSceneRuntime::MakeReducedPopulationStructuralParticipant */
    Result<std::unique_ptr<Runtime::SceneStructuralParticipant>> AiSceneRuntime::MakeReducedPopulationStructuralParticipant(
        const std::span<const AiControllerDescriptor> descriptors, std::shared_ptr<AiReducedPopulation> population,
        std::function<Result<Math::WorldCoordinate64>(const Runtime::RuntimeSceneView &, Runtime::EntityRef)> positions,
        std::optional<AiScenePerceptionGroupInput> perception) {
        using Output = Result<std::unique_ptr<Runtime::SceneStructuralParticipant>>;
        if (!IsOwnerThread())
            return Output::Failure(MakeError(AIErrors::RuntimeUnavailable));
        if (!population || !population->OwnerRevision() || !positions || controllerCatalog_)
            return Output::Failure(MakeError(AIErrors::SceneActivationInvalid, "Reduced transfers require a population and world poses."));
        return Output::Success(std::make_unique<Detail::AiSceneStructuralParticipant>(*this, descriptors, std::move(perception),
                                                                                      std::move(population), std::move(positions)));
    }
}  // namespace Horo::AI
