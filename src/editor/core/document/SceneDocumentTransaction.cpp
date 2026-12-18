#include "Horo/Editor/SceneDocumentTransaction.h"

#include "Horo/Scene/SceneSource.h"
#include "editor/core/document/SceneDocumentDuplicateIdentities.h"
#include "editor/core/document/SceneDocumentInternal.h"
#include "editor/core/document/SceneDocumentTransactionCapture.h"

#include <limits>

namespace Horo::Editor {
    using namespace SceneDocumentDetail;
    using namespace SceneTransactionCapture;

    namespace {
        /** @brief Build a stable typed rejection without translating a lower-layer error. */
        Error Rejected(const SceneTransactionFailure reason) {
            return MakeError(SceneTransactionError(reason));
        }

        /** @brief Include the detached buffers copied along with each placement in the preparation ceiling. */
        bool ChargePlacements(std::span<const ScenePrefabInstance> placements, std::size_t limit, std::size_t &bytes) noexcept {
            if (placements.size() > (limit - bytes) / sizeof(ScenePrefabInstance))
                return false;
            bytes += placements.size_bytes();
            for (const auto &placement : placements) {
                const auto values = EstimateOverrideMemoryBytes(placement.valueOverrides);
                const auto hierarchy = EstimateHierarchyMemoryBytes(placement.hierarchyOverrides);
                if (values > limit - bytes || hierarchy > limit - bytes - values)
                    return false;
                bytes += values + hierarchy;
            }
            return true;
        }

        /** @brief Keeps a proposed root readable under the same object ceiling as its opening snapshot. */
        bool FitsSnapshotLimit(const std::size_t objects, const std::size_t instances, const std::size_t children,
                               const std::size_t limit) noexcept {
            return objects <= limit && instances <= limit - objects && children <= limit - objects - instances;
        }

        /** @brief Reports pose changes from the validated object values on both sides of an edit. */
        bool ChangesWorldTransform(const SceneObjectReplacementDelta &edit) noexcept {
            if (!edit.before || !edit.after)
                return false;
            const auto &before = edit.before->object;
            const auto &after = edit.after->object;
            return before.parent != after.parent || before.localTransform != after.localTransform;
        }

        /** @brief Summarizes canonical differences without copying object snapshots. */
        SceneReplacementImpact DescribeReplacementImpact(const SceneObjectsReplacedDelta &delta) noexcept {
            SceneReplacementImpact impact;
            for (const auto &edit : delta.objects) {
                impact.createdObjects += !edit.before;
                impact.updatedObjects += edit.before.has_value() && edit.after.has_value();
                impact.removedObjects += !edit.after;
                impact.changesWorldTransforms |= ChangesWorldTransform(edit);
                const auto before = edit.before ? edit.before->object.components.camera : std::nullopt;
                const auto after = edit.after ? edit.after->object.components.camera : std::nullopt;
                impact.changesCameras |= before != after;
            }
            return impact;
        }

    }  // namespace

    struct SceneDocumentTransactions::State final {
        std::unique_ptr<SceneDocument> ownedDocument;
        std::unique_ptr<EditorHistory> ownedHistory;
        SceneDocument *document{};
        EditorHistory *history{};
        SceneTransactionSession session;
        std::uint64_t replacementEpoch{};
        std::thread::id ownerThread{std::this_thread::get_id()};
    };

    /** @copydoc SceneDocumentTransactions::SceneDocumentTransactions */
    SceneDocumentTransactions::SceneDocumentTransactions() noexcept = default;

    /** @copydoc SceneDocumentTransactions::~SceneDocumentTransactions */
    SceneDocumentTransactions::~SceneDocumentTransactions() {
        Shutdown();
    }

    /** @copydoc SceneDocumentTransactions::SceneDocumentTransactions */
    SceneDocumentTransactions::SceneDocumentTransactions(SceneDocumentTransactions &&other) noexcept
        : lifetime_(std::move(other.lifetime_)), state_(std::move(other.state_)) {
        if (lifetime_)
            lifetime_->owner = this;
    }

    /** @copydoc SceneDocumentTransactions::operator= */
    SceneDocumentTransactions &SceneDocumentTransactions::operator=(SceneDocumentTransactions &&other) noexcept {
        if (this != &other) {
            Shutdown();
            lifetime_ = std::move(other.lifetime_);
            state_ = std::move(other.state_);
            if (lifetime_)
                lifetime_->owner = this;
        }
        return *this;
    }

    /** @copydoc SceneDocumentTransactions::Create */
    Result<SceneDocumentTransactions> SceneDocumentTransactions::Create(const SceneTransactionSession session,
                                                                        std::vector<SceneObjectSnapshot> objects,
                                                                        std::vector<ScenePrefabInstance> prefabInstances) {
        if (!session.owner.IsValid() || !session.generation)
            return Result<SceneDocumentTransactions>::Failure(Rejected(SceneTransactionFailure::Invalid));
        auto state = std::make_unique<State>();
        state->ownedDocument = std::make_unique<SceneDocument>();
        state->ownedHistory = std::make_unique<EditorHistory>();
        state->document = state->ownedDocument.get();
        state->history = state->ownedHistory.get();
        if (auto loaded = state->document->LoadSaved(std::move(objects), std::move(prefabInstances)); loaded.HasError())
            return Result<SceneDocumentTransactions>::Failure(loaded.ErrorValue());
        state->session = session;
        state->replacementEpoch = state->document->m_replacementEpoch;
        SceneDocumentTransactions result;
        result.state_ = std::move(state);
        result.lifetime_ = std::make_shared<Lifetime>(Lifetime{&result});
        return Result<SceneDocumentTransactions>::Success(std::move(result));
    }

    /** @copydoc SceneDocumentTransactions::Bind */
    Result<SceneDocumentTransactions> SceneDocumentTransactions::Bind(SceneDocument &document, EditorHistory &history,
                                                                      const SceneTransactionSession session) {
        if (!session.owner.IsValid() || !session.generation)
            return Result<SceneDocumentTransactions>::Failure(Rejected(SceneTransactionFailure::Invalid));
        auto state = std::make_unique<State>();
        state->document = &document;
        state->history = &history;
        state->session = session;
        state->replacementEpoch = document.m_replacementEpoch;
        SceneDocumentTransactions result;
        result.state_ = std::move(state);
        result.lifetime_ = std::make_shared<Lifetime>(Lifetime{&result});
        return Result<SceneDocumentTransactions>::Success(std::move(result));
    }

    /** @copydoc SceneDocumentTransactions::CheckAccess */
    Result<void> SceneDocumentTransactions::CheckAccess() const {
        using enum SceneTransactionFailure;
        if (!state_)
            return Result<void>::Failure(Rejected(Closed));
        if (state_->ownerThread != std::this_thread::get_id())
            return Result<void>::Failure(Rejected(WrongThread));
        if (state_->document->m_replacementEpoch != state_->replacementEpoch)
            return Result<void>::Failure(Rejected(Stale));
        return Result<void>::Success();
    }

    /** @copydoc SceneDocumentTransactions::CheckCurrent */
    Result<void> SceneDocumentTransactions::CheckCurrent() const {
        return CheckAccess();
    }

    /** @copydoc SceneDocumentTransactions::Admit */
    Result<void> SceneDocumentTransactions::Admit(const SceneTransactionContext &context) const {
        using enum SceneTransactionFailure;
        if (auto access = CheckAccess(); access.HasError())
            return access;
        if (context.cancellation.IsCancellationRequested())
            return Result<void>::Failure(Rejected(Cancelled));
        if (!context.canEdit)
            return Result<void>::Failure(Rejected(Unauthorized));
        if (context.session != state_->session || context.revision != state_->document->Revision().value ||
            context.state != state_->document->State().value)
            return Result<void>::Failure(Rejected(Stale));
        return Result<void>::Success();
    }

    /** @copydoc SceneDocumentTransactions::IsDirty */
    Result<bool> SceneDocumentTransactions::IsDirty() const {
        if (auto access = CheckAccess(); access.HasError())
            return Result<bool>::Failure(access.ErrorValue());
        return Result<bool>::Success(state_->document->IsDirty());
    }

    /** @copydoc SceneDocumentTransactions::Snapshot */
    Result<SceneTransactionSnapshot> SceneDocumentTransactions::Snapshot(const SceneTransactionLimits limits) const {
        if (auto access = CheckAccess(); access.HasError())
            return Result<SceneTransactionSnapshot>::Failure(access.ErrorValue());
        const auto prefabCount = state_->document->m_prefabInstances.size();
        const auto childCount = state_->document->m_childScenes.size();
        std::size_t bytes{};
        if (!limits.maximumSnapshotObjects || limits.maximumSnapshotObjects > 16'384 ||
            !FitsSnapshotLimit(state_->document->Objects().size(), prefabCount, childCount, limits.maximumSnapshotObjects) ||
            !limits.maximumPreparedBytes || limits.maximumPreparedBytes > 64 * 1024 * 1024 ||
            !ChargeObjects(state_->document->Objects(), limits.maximumPreparedBytes, bytes))
            return Result<SceneTransactionSnapshot>::Failure(Rejected(SceneTransactionFailure::Capacity));
        if (!ChargePlacements(state_->document->m_prefabInstances, limits.maximumPreparedBytes, bytes))
            return Result<SceneTransactionSnapshot>::Failure(Rejected(SceneTransactionFailure::Capacity));
        if (childCount > (limits.maximumPreparedBytes - bytes) / sizeof(SceneChildReference))
            return Result<SceneTransactionSnapshot>::Failure(Rejected(SceneTransactionFailure::Capacity));
        auto value = state_->document->Snapshot();
        return Result<SceneTransactionSnapshot>::Success({state_->session, value.revision.value, value.state.value,
                                                          state_->document->IsDirty(), std::move(value.objects),
                                                          std::move(value.prefabInstances), std::move(value.childScenes)});
    }

    /** @copydoc SceneDocumentTransactions::PreparationBudget */
    Result<std::size_t> SceneDocumentTransactions::PreparationBudget(const std::span<const SceneObjectReplacement> changes,
                                                                     const SceneTransactionLimits limits) const {
        using enum SceneTransactionFailure;
        if (!limits.maximumChanges || limits.maximumChanges > 4096 || changes.size() > limits.maximumChanges ||
            !limits.maximumSnapshotObjects || limits.maximumSnapshotObjects > 16'384 || !limits.maximumPreparedBytes ||
            limits.maximumPreparedBytes > 64 * 1024 * 1024)
            return Result<std::size_t>::Failure(Rejected(Capacity));
        std::size_t rootBytes{};
        if (!FitsSnapshotLimit(state_->document->Objects().size(), state_->document->m_prefabInstances.size(),
                               state_->document->m_childScenes.size(), limits.maximumSnapshotObjects) ||
            !ChargeObjects(state_->document->Objects(), limits.maximumPreparedBytes / 3, rootBytes) ||
            !ChargePlacements(state_->document->m_prefabInstances, limits.maximumPreparedBytes / 3, rootBytes))
            return Result<std::size_t>::Failure(Rejected(Capacity));
        if (state_->history->m_impl->memoryBytes > (limits.maximumPreparedBytes - rootBytes * 3) / 2)
            return Result<std::size_t>::Failure(Rejected(Capacity));
        std::size_t incomingBytes{};
        const auto available = limits.maximumPreparedBytes - rootBytes * 3 - state_->history->m_impl->memoryBytes * 2;
        for (const auto &change : changes)
            if (change.desired && !ChargeObjects(std::span{&*change.desired, 1}, available / 4, incomingBytes))
                return Result<std::size_t>::Failure(Rejected(Capacity));
        return Result<std::size_t>::Success(available);
    }

    struct SceneDocumentTransactions::Prepared final {
        State *owner{};
        SceneTransactionContext context;
        std::vector<SceneObjectSnapshot> objects;
        std::optional<std::vector<ScenePrefabInstance>> instances;
        std::unique_ptr<SceneDocument> validated;
        std::unique_ptr<EditorHistory::Impl> history;
        bool consumed{};
        std::optional<DocumentStateId> replayState;

        /** @brief Stage, revalidate and publish a single-document placement edit. */
        static Result<SceneTransactionResult> CommitPlacement(SceneDocumentTransactions &port, const SceneTransactionContext &context,
                                                              SceneObjectsReplacedDelta delta, const SceneTransactionLimits limits,
                                                              const std::size_t budget) {
            Prepared prepared;
            prepared.owner = port.state_.get();
            prepared.context = context;
            if (auto staged = prepared.StageRoot(port, std::move(delta), limits, budget, false); staged.HasError())
                return Result<SceneTransactionResult>::Failure(staged.ErrorValue());
            if (auto valid = port.ValidatePrepared(prepared); valid.HasError())
                return Result<SceneTransactionResult>::Failure(valid.ErrorValue());
            return Result<SceneTransactionResult>::Success(port.PublishPrepared(prepared));
        }

        /** @brief Builds the detached root and complete semantic history before any owner publication. */
        Result<void> StageRoot(const SceneDocumentTransactions &port, SceneObjectsReplacedDelta delta, const SceneTransactionLimits limits,
                               const std::size_t budget, const bool coordinated) {
            auto candidate = owner->document->m_objects;
            ReplaceObjects(candidate, delta, false);
            const auto children = owner->document->m_childScenes.size();
            // The opening snapshot was checked by PreparationBudget. Count replacements only in the final root.
            auto candidateInstances = owner->document->m_prefabInstances;
            MutateReplacementPrefab<false>(candidateInstances, delta);
            if (!FitsSnapshotLimit(candidate.size(), candidateInstances.size(), children, limits.maximumSnapshotObjects))
                return Result<void>::Failure(Rejected(SceneTransactionFailure::Capacity));
            SceneDocument validatedRoot;
            if (auto valid = validatedRoot.LoadSaved(candidate, candidateInstances); valid.HasError())
                return Result<void>::Failure(valid.ErrorValue());
            const auto &document = *owner->document;
            if (document.m_revision.value == std::numeric_limits<std::uint64_t>::max() ||
                document.m_nextStateId == std::numeric_limits<std::uint64_t>::max())
                return Result<void>::Failure(Rejected(SceneTransactionFailure::Capacity));
            std::vector<SceneObjectId> affected;
            affected.reserve(delta.objects.size());
            for (const auto &change : delta.objects)
                affected.push_back(change.object);
            SceneCommandDelta semantic = std::move(delta);
            const auto bytes = EstimateMemoryBytes(semantic, affected.size());
            if (bytes > kMaximumHistoryBytes || bytes > budget)
                return Result<void>::Failure(Rejected(SceneTransactionFailure::Capacity));
            EditorHistory::Impl preparedHistory = *owner->history->m_impl;
            PushHistory(preparedHistory, HistoryRecord{document.m_state, DocumentStateId{document.m_nextStateId}, std::move(semantic),
                                                       std::move(affected), bytes});
            if (auto admitted = port.Admit(context); admitted.HasError())
                return Result<void>::Failure(admitted.ErrorValue());
            preparedHistory.undo.back().coordinated = coordinated;
            const auto &replacement = std::get<SceneObjectsReplacedDelta>(preparedHistory.undo.back().delta);
            if (replacement.prefabCreation)
                preparedHistory.undo.back().affectedPrefabInstances.push_back(replacement.prefabCreation->instance.instanceId);
            if (replacement.prefabRemoval)
                for (const auto &removed : replacement.prefabRemoval->instances)
                    preparedHistory.undo.back().affectedPrefabInstances.push_back(removed.instance.instanceId);
            for (const auto &value : replacement.prefabValues)
                preparedHistory.undo.back().affectedPrefabInstances.push_back(value.instance);
            objects = std::move(candidate);
            instances = std::move(candidateInstances);
            this->validated = std::make_unique<SceneDocument>(std::move(validatedRoot));
            this->history = std::make_unique<EditorHistory::Impl>(std::move(preparedHistory));
            return Result<void>::Success();
        }
    };

    /** @copydoc SceneDocumentTransactions::Prepare */
    Result<std::shared_ptr<SceneDocumentTransactions::Prepared>> SceneDocumentTransactions::Prepare(
        const SceneTransactionContext &context, const std::span<const SceneObjectReplacement> changes, const SceneTransactionLimits limits,
        const bool coordinated) const {
        using Return = Result<std::shared_ptr<Prepared>>;
        if (auto admitted = Admit(context); admitted.HasError())
            return Return::Failure(admitted.ErrorValue());
        const auto budget = PreparationBudget(changes, limits);
        if (budget.HasError())
            return Return::Failure(budget.ErrorValue());
        auto prepared = std::make_shared<Prepared>();
        prepared->owner = state_.get();
        prepared->context = context;
        if (changes.empty())
            return Return::Success(std::move(prepared));
        auto captured = CaptureReplacements(state_->document->m_objects, changes);
        if (captured.HasError())
            return Return::Failure(captured.ErrorValue());
        auto delta = std::move(captured).Value();
        if (EstimateTypedDeltaMemoryBytes(delta) > limits.maximumPreparedBytes)
            return Return::Failure(Rejected(SceneTransactionFailure::Capacity));
        if (delta.objects.empty())
            return Return::Success(std::move(prepared));
        if (auto staged = prepared->StageRoot(*this, std::move(delta), limits, budget.Value(), coordinated); staged.HasError())
            return Return::Failure(staged.ErrorValue());
        return Return::Success(std::move(prepared));
    }

    /** @copydoc SceneDocumentTransactions::ValidatePrepared */
    Result<void> SceneDocumentTransactions::ValidatePrepared(const Prepared &prepared) const {
        if (prepared.owner != state_.get() || prepared.consumed)
            return Result<void>::Failure(Rejected(SceneTransactionFailure::Stale));
        return Admit(prepared.context);
    }

    /** @copydoc SceneDocumentTransactions::PublishPrepared */
    SceneTransactionResult SceneDocumentTransactions::PublishPrepared(Prepared &prepared) noexcept {
        prepared.consumed = true;
        if (!prepared.history)
            return {prepared.context.revision, prepared.context.state, false};
        state_->history->m_impl->undo.swap(prepared.history->undo);
        state_->history->m_impl->redo.swap(prepared.history->redo);
        state_->history->m_impl->memoryBytes = prepared.history->memoryBytes;
        if (prepared.instances)
            state_->document->m_prefabInstances.swap(*prepared.instances);
        auto result = PublishRoot(prepared.objects, *prepared.validated);
        if (prepared.replayState) {
            state_->document->m_state = *prepared.replayState;
            result.state = prepared.replayState->value;
        }
        return result;
    }

    /** @copydoc SceneDocumentTransactions::PreparedContext */
    SceneTransactionContext SceneDocumentTransactions::PreparedContext(const Prepared &prepared) const noexcept {
        auto result = prepared.context;
        if (prepared.history) {
            ++result.revision;
            result.state = prepared.replayState ? prepared.replayState->value : state_->document->m_nextStateId;
        }
        return result;
    }

    /** @copydoc SceneDocumentTransactions::PrepareReplay */
    Result<std::shared_ptr<SceneDocumentTransactions::Prepared>> SceneDocumentTransactions::PrepareReplay(
        const SceneTransactionContext &context, const bool redo) {
        using Return = Result<std::shared_ptr<Prepared>>;
        if (auto admitted = Admit(context); admitted.HasError())
            return Return::Failure(admitted.ErrorValue());
        const auto &source = redo ? state_->history->m_impl->redo : state_->history->m_impl->undo;
        if (source.empty() || state_->document->m_revision.value == UINT64_MAX || state_->document->m_nextStateId == UINT64_MAX)
            return Return::Failure(Rejected(SceneTransactionFailure::Stale));
        const auto &entry = source.back();
        if (auto valid = ValidateReplay(state_->document->m_objects, entry.delta, redo); valid.HasError())
            return Return::Failure(valid.ErrorValue());
        auto prepared = std::make_shared<Prepared>();
        prepared->owner = state_.get();
        prepared->context = context;
        prepared->objects = state_->document->m_objects;
        auto instances = state_->document->m_prefabInstances;
        if (redo)
            ApplyDelta(prepared->objects, instances, entry.delta);
        else
            RevertDelta(prepared->objects, instances, entry.delta);
        prepared->validated = std::make_unique<SceneDocument>();
        if (auto valid = prepared->validated->LoadSaved(prepared->objects, instances); valid.HasError())
            return Return::Failure(valid.ErrorValue());
        prepared->instances = std::move(instances);
        prepared->replayState = redo ? entry.afterState : entry.beforeState;
        prepared->history = std::make_unique<EditorHistory::Impl>(*state_->history->m_impl);
        auto &from = redo ? prepared->history->redo : prepared->history->undo;
        auto &to = redo ? prepared->history->undo : prepared->history->redo;
        to.push_back(std::move(from.back()));
        from.pop_back();
        return Return::Success(std::move(prepared));
    }

    namespace {
        /** @brief Reserve member and component identities without advancing the live document counters. */
        Result<void> AppendUnpackedMembers(SceneObjectsReplacedDelta &delta, const std::span<const SceneObjectSnapshot> existing,
                                           std::span<SceneObjectSnapshot> members, const SceneObjectId first,
                                           DuplicatedIdentityCounters counters) {
            const auto parent = delta.prefabRemoval->instances.front().instance.parent;
            if (first.value == 0 || members.size() > std::numeric_limits<std::uint64_t>::max() - first.value)
                return Result<void>::Failure(Rejected(SceneTransactionFailure::Capacity));
            delta.objects.reserve(members.size());
            for (auto &member : members) {
                const auto index = delta.objects.size();
                const bool validParent =
                    index == 0 ? member.parent == parent
                               : member.parent && member.parent->value >= first.value && member.parent->value < member.id.value;
                if (!validParent || member.id.value != first.value + index || member.generated)
                    return Result<void>::Failure(Rejected(SceneTransactionFailure::Invalid));
                auto duplicate = PrepareDuplicatedObject(existing, member, counters);
                if (duplicate.HasError())
                    return Result<void>::Failure(duplicate.ErrorValue());
                counters = duplicate.Value().counters;
                member.components = std::move(duplicate).Value().components;
                delta.objects.push_back({member.id, std::nullopt, IndexedSceneObject{std::move(member), existing.size() + index}});
            }
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc SceneDocumentTransactions::PastePrefab */
    Result<Prefab::PrefabInstanceId> SceneDocumentTransactions::PastePrefab(const SceneTransactionContext &context,
                                                                            ScenePrefabInstance copy,
                                                                            const std::optional<SceneObjectId> parent) {
        using Return = Result<Prefab::PrefabInstanceId>;
        if (auto admitted = Admit(context); admitted.HasError())
            return Return::Failure(admitted.ErrorValue());
        const auto &document = *state_->document;
        if (auto valid = ValidatePrefabParent(document.m_objects, parent); valid.HasError())
            return Return::Failure(valid.ErrorValue());
        const auto budget = PreparationBudget({}, {});
        if (budget.HasError())
            return Return::Failure(budget.ErrorValue());
        if (EstimateOverrideMemoryBytes(copy.valueOverrides) + EstimateHierarchyMemoryBytes(copy.hierarchyOverrides) > budget.Value() / 4)
            return Return::Failure(Rejected(SceneTransactionFailure::Capacity));
        auto id = AllocatePrefabInstanceId(document.m_nextPrefabInstanceId);
        if (id.HasError())
            return Return::Failure(id.ErrorValue());
        copy.instanceId = id.Value();
        copy.parent = parent;
        SceneObjectsReplacedDelta delta;
        delta.prefabCreation = CreatedPrefabInstanceDelta{std::move(copy), document.m_prefabInstances.size()};
        if (auto commit = Prepared::CommitPlacement(*this, context, std::move(delta), {}, budget.Value()); commit.HasError())
            return Return::Failure(commit.ErrorValue());
        return id;
    }

    /** @copydoc SceneDocumentTransactions::UnpackPrefab */
    Result<SceneTransactionResult> SceneDocumentTransactions::UnpackPrefab(const SceneTransactionContext &context,
                                                                           const ScenePrefabInstance &expected,
                                                                           std::vector<SceneObjectSnapshot> members,
                                                                           const SceneTransactionLimits limits) {
        using Return = Result<SceneTransactionResult>;
        if (auto admitted = Admit(context); admitted.HasError())
            return Return::Failure(admitted.ErrorValue());
        const auto budget = PreparationBudget({}, limits);
        if (budget.HasError())
            return Return::Failure(budget.ErrorValue());
        std::size_t incomingBytes{};
        if (members.empty() || members.size() > limits.maximumChanges || !ChargeObjects(members, budget.Value() / 4, incomingBytes))
            return Return::Failure(Rejected(SceneTransactionFailure::Capacity));
        auto &document = *state_->document;
        auto &placements = document.m_prefabInstances;
        auto selected = FindEditablePrefabInstance(document.m_objects, placements, expected.instanceId);
        if (selected.HasError())
            return Return::Failure(selected.ErrorValue());
        if (*selected.Value() != expected)
            return Return::Failure(Rejected(SceneTransactionFailure::Stale));
        SceneObjectsReplacedDelta delta;
        const auto index = static_cast<std::size_t>(selected.Value() - placements.data());
        delta.prefabRemoval = DeletedPrefabInstancesDelta{{IndexedPrefabInstance{expected, index}}};
        const DuplicatedIdentityCounters counters{document.m_nextAiAgentId,
                                                  document.m_nextBehaviorInstanceId,
                                                  document.m_nextNavigationSurfaceId,
                                                  document.m_nextNavigationRegionId,
                                                  document.m_nextNavigationModifierId,
                                                  document.m_nextNavigationLinkId};
        if (auto appended = AppendUnpackedMembers(delta, document.m_objects, members, document.NextObjectId(), counters);
            appended.HasError())
            return Return::Failure(appended.ErrorValue());
        return Prepared::CommitPlacement(*this, context, std::move(delta), limits, budget.Value());
    }

    /** @copydoc SceneDocumentTransactions::PreparePrefabReplacement */
    Result<SceneDocumentTransactions::PrefabReplacement> SceneDocumentTransactions::PreparePrefabReplacement(
        const SceneTransactionContext &context, const SceneObjectId root, const Prefab::PrefabAssetReference &source,
        const SceneTransactionLimits limits) const {
        using Return = Result<PrefabReplacement>;
        if (auto admitted = Admit(context); admitted.HasError())
            return Return::Failure(admitted.ErrorValue());
        const auto budget = PreparationBudget({}, limits);
        if (budget.HasError())
            return Return::Failure(budget.ErrorValue());
        const auto &document = *state_->document;
        const auto selected = FindObject(document.m_objects, root);
        if (selected == document.m_objects.end() || !source.IsValid())
            return Return::Failure(Rejected(SceneTransactionFailure::Invalid));
        auto captured = CapturePrefabSubtree(document.m_objects, document.m_prefabInstances, root, limits.maximumChanges);
        if (captured.HasError())
            return Return::Failure(captured.ErrorValue());
        auto instance = AllocatePrefabInstanceId(document.m_nextPrefabInstanceId);
        if (instance.HasError())
            return Return::Failure(instance.ErrorValue());
        auto delta = std::move(captured).Value();
        delta.prefabCreation = CreatedPrefabInstanceDelta{{instance.Value(), source, selected->parent, selected->localTransform},
                                                          document.m_prefabInstances.size()};
        auto prepared = std::make_shared<Prepared>();
        prepared->owner = state_.get();
        prepared->context = context;
        if (auto staged = prepared->StageRoot(*this, std::move(delta), limits, budget.Value(), false); staged.HasError())
            return Return::Failure(staged.ErrorValue());
        PrefabReplacement result;
        result.prepared_ = std::move(prepared);
        result.instance_ = instance.Value();
        return Return::Success(std::move(result));
    }

    /** @copydoc SceneDocumentTransactions::PreparePrefabValues */
    Result<std::shared_ptr<SceneDocumentTransactions::Prepared>> SceneDocumentTransactions::PreparePrefabValues(
        const SceneTransactionContext &context, const std::span<const ScenePrefabInstance> placements,
        const std::uint64_t expectedReplacementEpoch, const SceneTransactionLimits limits) const {
        using Return = Result<std::shared_ptr<Prepared>>;
        if (auto admitted = Admit(context); admitted.HasError())
            return Return::Failure(admitted.ErrorValue());
        const auto budget = PreparationBudget({}, limits);
        if (budget.HasError())
            return Return::Failure(budget.ErrorValue());
        const auto &current = state_->document->m_prefabInstances;
        if (placements.size() != current.size() || state_->document->m_replacementEpoch != expectedReplacementEpoch)
            return Return::Failure(Rejected(SceneTransactionFailure::Stale));

        SceneObjectsReplacedDelta delta;
        std::size_t retainedBytes{};
        for (std::size_t index = 0; index < current.size(); ++index) {
            const auto &before = current[index];
            const auto &after = placements[index];
            if (before.instanceId != after.instanceId || before.sourcePrefab != after.sourcePrefab || before.parent != after.parent ||
                before.rootTransform != after.rootTransform)
                return Return::Failure(Rejected(SceneTransactionFailure::Stale));
            if (before.valueOverrides == after.valueOverrides)
                continue;
            const auto bytes = EstimateOverrideMemoryBytes(before.valueOverrides) + EstimateOverrideMemoryBytes(after.valueOverrides);
            if (delta.prefabValues.size() == limits.maximumChanges || bytes > budget.Value() - retainedBytes)
                return Return::Failure(Rejected(SceneTransactionFailure::Capacity));
            retainedBytes += bytes;
            delta.prefabValues.push_back(
                {before.instanceId, before.valueOverrides, after.valueOverrides, bytes, state_->document->m_replacementEpoch});
        }
        if (delta.prefabValues.empty())
            return Return::Failure(Rejected(SceneTransactionFailure::Invalid));
        auto prepared = std::make_shared<Prepared>();
        prepared->owner = state_.get();
        prepared->context = context;
        if (auto staged = prepared->StageRoot(*this, std::move(delta), limits, budget.Value(), true); staged.HasError())
            return Return::Failure(staged.ErrorValue());
        return Return::Success(std::move(prepared));
    }

    namespace {
        /** @brief Identifies only the Scene half of a scoped Prefab Apply. */
        bool IsPrefabValueHistory(const SceneDocumentDetail::HistoryRecord &record) noexcept {
            const auto *delta = std::get_if<SceneDocumentDetail::SceneObjectsReplacedDelta>(&record.delta);
            return record.coordinated && delta && !delta->prefabValues.empty();
        }
    }  // namespace

    /** @copydoc SceneDocumentTransactions::NextPrefabValueState */
    Result<std::optional<std::uint64_t>> SceneDocumentTransactions::NextPrefabValueState(const SceneTransactionContext &context,
                                                                                         const bool redo) const {
        using Return = Result<std::optional<std::uint64_t>>;
        if (auto admitted = Admit(context); admitted.HasError())
            return Return::Failure(admitted.ErrorValue());
        const auto &history = redo ? state_->history->m_impl->redo : state_->history->m_impl->undo;
        if (history.empty() || !IsPrefabValueHistory(history.back()))
            return Return::Success(std::nullopt);
        return Return::Success(history.back().afterState.value);
    }

    /** @copydoc SceneDocumentTransactions::HasPrefabValueHistory */
    bool SceneDocumentTransactions::HasPrefabValueHistory(const std::uint64_t state, const bool redo) const noexcept {
        const auto &history = redo ? state_->history->m_impl->redo : state_->history->m_impl->undo;
        return std::ranges::any_of(history, [state](const auto &record) {
            return IsPrefabValueHistory(record) && record.afterState.value == state;
        });
    }

    /** @copydoc SceneDocumentTransactions::RetirePrefabValueHistory */
    bool SceneDocumentTransactions::RetirePrefabValueHistory(const std::function<bool(std::uint64_t, bool)> &unavailable) noexcept {
        auto &history = *state_->history->m_impl;
        const auto retire = [&](auto &records, const bool redo) {
            const auto boundary = std::find_if(records.rbegin(), records.rend(), [&](const auto &record) {
                return IsPrefabValueHistory(record) && unavailable(record.afterState.value, redo);
            }).base();
            for (auto record = records.begin(); record != boundary; ++record)
                history.memoryBytes -= record->memoryBytes;
            const bool retired = boundary != records.begin();
            records.erase(records.begin(), boundary);
            return retired;
        };
        const bool undoRetired = retire(history.undo, false);
        return retire(history.redo, true) || undoRetired;
    }

    /** @copydoc SceneDocumentTransactions::EncodePreparedScene */
    std::string SceneDocumentTransactions::EncodePreparedScene(const Prepared &prepared) const {
        return SceneSource::EncodeSceneSource({prepared.objects, *prepared.instances});
    }

    /** @copydoc SceneDocumentTransactions::CommitPrefabReplacement */
    Result<SceneTransactionResult> SceneDocumentTransactions::CommitPrefabReplacement(const PrefabReplacement &replacement) {
        if (!replacement.prepared_)
            return Result<SceneTransactionResult>::Failure(Rejected(SceneTransactionFailure::Invalid));
        if (auto valid = ValidatePrepared(*replacement.prepared_); valid.HasError())
            return Result<SceneTransactionResult>::Failure(valid.ErrorValue());
        return Result<SceneTransactionResult>::Success(PublishPrepared(*replacement.prepared_));
    }

    /** @copydoc SceneDocumentTransactions::PreviewReplacements */
    Result<SceneDocumentTransactions::ReplacementPreview> SceneDocumentTransactions::PreviewReplacements(
        const SceneTransactionContext &context, std::vector<SceneObjectReplacement> changes, const SceneTransactionLimits limits) const {
        auto prepared = Prepare(context, changes, limits);
        if (prepared.HasError())
            return Result<ReplacementPreview>::Failure(prepared.ErrorValue());
        ReplacementPreview preview;
        if (prepared.Value()->history) {
            const auto &edit = prepared.Value()->history->undo.back();
            preview.impact_ = DescribeReplacementImpact(std::get<SceneObjectsReplacedDelta>(edit.delta));
            // Moving a vector preserves the caller's mutable references, including nested string buffers.
            // Copy only effective operations in the order retained by CaptureReplacements.
            preview.changes_.reserve(edit.affectedObjects.size());
            for (const auto &change : changes) {
                const auto next = preview.changes_.size();
                if (next < edit.affectedObjects.size() && change.object == edit.affectedObjects[next])
                    preview.changes_.push_back(change);
            }
            if (preview.changes_.size() != edit.affectedObjects.size())
                return Result<ReplacementPreview>::Failure(Rejected(SceneTransactionFailure::Invalid));
        }
        if (auto valid = ValidatePrepared(*prepared.Value()); valid.HasError())
            return Result<ReplacementPreview>::Failure(valid.ErrorValue());
        preview.owner_ = lifetime_;
        preview.context_ = context;
        preview.limits_ = limits;
        return Result<ReplacementPreview>::Success(std::move(preview));
    }

    /** @copydoc SceneDocumentTransactions::ApplyReviewedReplacements */
    Result<SceneTransactionResult> SceneDocumentTransactions::ApplyReviewedReplacements(const SceneTransactionContext &approval,
                                                                                        ReplacementPreview preview) {
        if (!lifetime_ || preview.owner_.lock() != lifetime_)
            return Result<SceneTransactionResult>::Failure(Rejected(SceneTransactionFailure::Stale));
        if (auto admitted = Admit(preview.context_); admitted.HasError())
            return Result<SceneTransactionResult>::Failure(admitted.ErrorValue());
        auto context = approval;
        context.cancellation = CancellationToken::AnyOf(approval.cancellation, preview.context_.cancellation);
        // Rebuild against live history because saving and maintenance can occur while the review is open.
        return Execute(context, preview.changes_, preview.limits_);
    }

    /** @copydoc SceneDocumentTransactions::Execute */
    Result<SceneTransactionResult> SceneDocumentTransactions::Execute(const SceneTransactionContext &context,
                                                                      const std::span<const SceneObjectReplacement> changes,
                                                                      const SceneTransactionLimits limits) {
        auto prepared = Prepare(context, changes, limits);
        if (prepared.HasError())
            return Result<SceneTransactionResult>::Failure(prepared.ErrorValue());
        if (auto valid = ValidatePrepared(*prepared.Value()); valid.HasError())
            return Result<SceneTransactionResult>::Failure(valid.ErrorValue());
        return Result<SceneTransactionResult>::Success(PublishPrepared(*prepared.Value()));
    }

    /** @copydoc SceneDocumentTransactions::PublishRoot */
    SceneTransactionResult SceneDocumentTransactions::PublishRoot(std::vector<SceneObjectSnapshot> &candidate,
                                                                  const SceneDocument &validated) noexcept {
        auto &owner = *state_->document;
        owner.m_objects.swap(candidate);
        owner.m_nextObjectId = std::max(owner.m_nextObjectId, validated.m_nextObjectId);
        owner.m_nextBehaviorInstanceId = std::max(owner.m_nextBehaviorInstanceId, validated.m_nextBehaviorInstanceId);
        owner.m_nextPrefabInstanceId = std::max(owner.m_nextPrefabInstanceId, validated.m_nextPrefabInstanceId);
        owner.m_nextNavigationSurfaceId = std::max(owner.m_nextNavigationSurfaceId, validated.m_nextNavigationSurfaceId);
        owner.m_nextNavigationRegionId = std::max(owner.m_nextNavigationRegionId, validated.m_nextNavigationRegionId);
        owner.m_nextNavigationModifierId = std::max(owner.m_nextNavigationModifierId, validated.m_nextNavigationModifierId);
        owner.m_nextNavigationLinkId = std::max(owner.m_nextNavigationLinkId, validated.m_nextNavigationLinkId);
        owner.m_nextAiAgentId = std::max(owner.m_nextAiAgentId, validated.m_nextAiAgentId);
        ++owner.m_revision.value;
        owner.m_state = DocumentStateId{owner.m_nextStateId++};
        return {owner.m_revision.value, owner.m_state.value, true};
    }

    /** @copydoc SceneDocumentHistoryReplay::Execute */
    Result<SceneCommandResult> SceneDocumentHistoryReplay::Execute(SceneDocument &document, EditorHistory &historyOwner,
                                                                   const bool redoDirection) {
        const auto &source = redoDirection ? historyOwner.m_impl->redo : historyOwner.m_impl->undo;
        if (source.empty())
            return Result<SceneCommandResult>::Failure(
                MakeError(redoDirection ? SceneDocumentErrors::NothingToRedo : SceneDocumentErrors::NothingToUndo));
        const auto &entry = source.back();
        if (entry.coordinated)
            return Result<SceneCommandResult>::Failure(Rejected(SceneTransactionFailure::Stale));
        if (auto valid = ValidateReplay(document.m_objects, entry.delta, redoDirection); valid.HasError())
            return Result<SceneCommandResult>::Failure(valid.ErrorValue());
        if (document.m_revision.value == std::numeric_limits<std::uint64_t>::max())
            return Result<SceneCommandResult>::Failure(Rejected(SceneTransactionFailure::Capacity));
        auto objects = document.m_objects;
        auto instances = document.m_prefabInstances;
        if (redoDirection)
            ApplyDelta(objects, instances, entry.delta);
        else
            RevertDelta(objects, instances, entry.delta);
        SceneDocument validated;
        if (auto valid = validated.LoadSaved(objects, instances); valid.HasError())
            return Result<SceneCommandResult>::Failure(valid.ErrorValue());
        const auto state = redoDirection ? entry.afterState : entry.beforeState;
        auto result = HistoryCommandResult(document, entry, redoDirection ? DocumentChangeKind::Redone : DocumentChangeKind::Undone);
        result.revision.value = document.m_revision.value + 1;
        result.state = state;
        EditorHistory::Impl history = *historyOwner.m_impl;
        auto &from = redoDirection ? history.redo : history.undo;
        auto &to = redoDirection ? history.undo : history.redo;
        to.push_back(std::move(from.back()));
        from.pop_back();
        document.m_objects.swap(objects);
        document.m_prefabInstances.swap(instances);
        historyOwner.m_impl->undo.swap(history.undo);
        historyOwner.m_impl->redo.swap(history.redo);
        ++document.m_revision.value;
        document.m_state = state;
        return Result<SceneCommandResult>::Success(std::move(result));
    }

    /** @copydoc SceneDocumentTransactions::Replay */
    Result<SceneTransactionResult> SceneDocumentTransactions::Replay(const SceneTransactionContext &context, const bool redo) {
        if (auto admitted = Admit(context); admitted.HasError())
            return Result<SceneTransactionResult>::Failure(admitted.ErrorValue());
        SceneDocumentCommandExecutor executor{*state_->document, *state_->history};
        auto result = redo ? executor.Redo() : executor.Undo();
        if (result.HasError())
            return Result<SceneTransactionResult>::Failure(result.ErrorValue());
        return Result<SceneTransactionResult>::Success(
            {result.Value().revision.value, result.Value().state.value, result.Value().committed});
    }

    /** @copydoc SceneDocumentTransactions::MarkSaved */
    Result<void> SceneDocumentTransactions::MarkSaved(const SceneTransactionContext &context) {
        if (auto admitted = Admit(context); admitted.HasError())
            return admitted;
        return state_->document->MarkSaved({context.revision}, {context.state});
    }

    /** @copydoc SceneDocumentTransactions::Shutdown */
    void SceneDocumentTransactions::Shutdown() noexcept {
        if (lifetime_)
            lifetime_->owner = nullptr;
        lifetime_.reset();
        state_.reset();
    }
}  // namespace Horo::Editor
