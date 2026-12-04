#include "Horo/Navigation/NavigationBakeJobs.h"

#include "Horo/Foundation/OperationStore.h"
#include "Horo/Navigation/NavigationErrors.h"

#include <algorithm>
#include <array>
#include <exception>
#include <limits>
#include <mutex>
#include <ranges>
#include <string_view>
#include <utility>

namespace Horo::Navigation {
    namespace NavigationBakeJobDetail {
        struct SharedState final {  // NOSONAR(cpp:S5414) Lock() protects the intentionally co-located shared job state.

            [[nodiscard]] std::unique_lock<std::mutex> Lock() const {
                return std::unique_lock{mutex_};
            }

            NavigationBakeJobSnapshot snapshot;
            std::shared_ptr<CancellationSource> cancellation;
            OperationStore *operations{};
            std::shared_ptr<NavigationBakePublicationReceipt> publicationReceipt;
            std::function<void(const NavigationBakeJobSnapshot &)> observe;

        private:
            mutable std::mutex mutex_;
        };
    }  // namespace NavigationBakeJobDetail

    namespace {
        constexpr std::array Stages{NavigationBakeJobStage::PartitionGather, NavigationBakeJobStage::TileBuild,
                                    NavigationBakeJobStage::Validation, NavigationBakeJobStage::Publication};

        [[nodiscard]] std::string_view StageName(const NavigationBakeJobStage stage) noexcept {
            using enum NavigationBakeJobStage;
            switch (stage) {
                case PartitionGather:
                    return "partition_gather";
                case TileBuild:
                    return "tile_build";
                case Validation:
                    return "validation";
                case Publication:
                    return "publication";
                case Count:
                    break;
            }
            return "invalid";
        }

        [[nodiscard]] std::string_view ResourceName(const NavigationBakeBudgetResource resource) noexcept {
            using enum NavigationBakeBudgetResource;
            switch (resource) {
                case ConcurrentJobs:
                    return "concurrent_jobs";
                case ResidentMemory:
                    return "resident_memory";
                case TemporaryStorage:
                    return "temporary_storage";
                case WorkItems:
                    return "work_items";
                case WorkUnits:
                    return "work_units";
                case Count:
                    break;
            }
            return "invalid";
        }

        template <typename T> [[nodiscard]] Result<T> BakeFailure(const ErrorCodeDescriptor &descriptor) {
            auto error = MakeError(descriptor);
            return Result<T>::Failure(std::move(error));
        }

        [[nodiscard]] bool AddWouldOverflow(const std::uint64_t left, const std::uint64_t right) noexcept {
            return right > std::numeric_limits<std::uint64_t>::max() - left;
        }

        struct Preflight final {
            std::uint64_t totalWorkUnits{};
            std::optional<NavigationBakeBudgetResource> limitingResource;
        };

        [[nodiscard]] bool HasValidBudget(const NavigationBakeJobBudget &budget) noexcept {
            return budget.maximumConcurrentJobs > 0 && budget.maximumResidentBytes > 0 && budget.maximumTemporaryBytes > 0 &&
                   budget.maximumWorkItems > 0 && budget.maximumWorkUnits > 0 && budget.childDrainTimeout.ToNanoseconds() > 0;
        }

        [[nodiscard]] Result<std::optional<NavigationBakeBudgetResource>> InspectWorkItem(const NavigationBakeWorkItem &item,
                                                                                          const NavigationBakeJobBudget &budget,
                                                                                          std::uint64_t &totalTemporaryBytes,
                                                                                          std::uint64_t &totalWorkUnits) {
            using enum NavigationBakeBudgetResource;
            if (static_cast<std::size_t>(item.stage) >= Stages.size() || !item.execute || item.workUnits == 0)
                return BakeFailure<std::optional<NavigationBakeBudgetResource>>(NavigationErrors::BakeJobInvalid);
            if (item.residentBytes > budget.maximumResidentBytes)
                return Result<std::optional<NavigationBakeBudgetResource>>::Success(ResidentMemory);
            if (AddWouldOverflow(totalTemporaryBytes, item.temporaryBytes))
                return Result<std::optional<NavigationBakeBudgetResource>>::Success(TemporaryStorage);
            totalTemporaryBytes += item.temporaryBytes;
            if (totalTemporaryBytes > budget.maximumTemporaryBytes)
                return Result<std::optional<NavigationBakeBudgetResource>>::Success(TemporaryStorage);
            if (AddWouldOverflow(totalWorkUnits, item.workUnits))
                return Result<std::optional<NavigationBakeBudgetResource>>::Success(WorkUnits);
            totalWorkUnits += item.workUnits;
            if (totalWorkUnits > budget.maximumWorkUnits)
                return Result<std::optional<NavigationBakeBudgetResource>>::Success(WorkUnits);
            return Result<std::optional<NavigationBakeBudgetResource>>::Success(std::nullopt);
        }

        /** @brief Requires a fresh receipt with exactly one final publication item when host commit tracking is supplied. */
        [[nodiscard]] bool HasValidPublicationReceipt(const NavigationBakeJobDescriptor &descriptor) noexcept {
            if (descriptor.execution == NavigationBakeExecutionMode::ValidateOnly)
                return !descriptor.publicationReceipt;
            return !descriptor.publicationReceipt ||
                   (!descriptor.publicationReceipt->IsCommitted() &&
                    std::ranges::count(descriptor.work, NavigationBakeJobStage::Publication, &NavigationBakeWorkItem::stage) == 1);
        }

        /** @brief Validates operation admission independently of work accounting and stage-order inspection. */
        [[nodiscard]] bool HasValidDescriptorInputs(const NavigationBakeJobDescriptor &descriptor) noexcept {
            return !descriptor.title.empty() && !descriptor.work.empty() && HasValidBudget(descriptor.budget) &&
                   descriptor.execution < NavigationBakeExecutionMode::Count && HasValidPublicationReceipt(descriptor);
        }

        [[nodiscard]] Result<Preflight> Validate(const NavigationBakeJobDescriptor &descriptor) {
            const auto &budget = descriptor.budget;
            if (!HasValidDescriptorInputs(descriptor))
                return BakeFailure<Preflight>(NavigationErrors::BakeJobInvalid);

            if (descriptor.work.size() > budget.maximumWorkItems)
                return Result<Preflight>::Success(Preflight{.limitingResource = NavigationBakeBudgetResource::WorkItems});

            std::array<bool, Stages.size()> observed{};
            std::size_t priorStage{};
            std::uint64_t totalWorkUnits{};
            std::uint64_t totalTemporaryBytes{};
            for (const auto &item : descriptor.work) {
                const auto stageIndex = static_cast<std::size_t>(item.stage);
                if (stageIndex < priorStage)
                    return BakeFailure<Preflight>(NavigationErrors::BakeJobInvalid);
                auto inspected = InspectWorkItem(item, budget, totalTemporaryBytes, totalWorkUnits);
                if (inspected.HasError())
                    return Result<Preflight>::Failure(inspected.ErrorValue());
                if (inspected.Value().has_value())
                    return Result<Preflight>::Success(Preflight{.limitingResource = inspected.Value()});
                priorStage = stageIndex;
                observed[stageIndex] = true;
            }
            if (const std::array required = descriptor.execution == NavigationBakeExecutionMode::ValidateOnly
                                                ? std::array{true, false, true, false}
                                                : std::array{true, true, true, true};
                observed != required)
                return BakeFailure<Preflight>(NavigationErrors::BakeJobInvalid);
            return Result<Preflight>::Success(Preflight{.totalWorkUnits = totalWorkUnits});
        }

        void PublishProgress(const std::shared_ptr<NavigationBakeJobDetail::SharedState> &state, const NavigationBakeJobStage stage,
                             const std::uint64_t completedUnits) {
            float normalized{};
            OperationId operation;
            {
                auto lock = state->Lock();
                if (state->snapshot.IsTerminal())
                    return;
                state->snapshot.state = NavigationBakeJobState::Running;
                state->snapshot.stage = stage;
                state->snapshot.completedWorkUnits = std::max(state->snapshot.completedWorkUnits, completedUnits);
                ++state->snapshot.revision;
                normalized = static_cast<float>(state->snapshot.Progress());
                operation = state->snapshot.operation;
            }
            static_cast<void>(state->operations->Update(operation, OperationUpdate{.state = OperationState::Running,
                                                                                   .phase = std::string{StageName(stage)},
                                                                                   .message = "Navigation bake in progress",
                                                                                   .progress = normalized}));
            if (state->observe) {
                NavigationBakeJobSnapshot snapshot;
                {
                    auto lock = state->Lock();
                    snapshot = state->snapshot;
                }
                state->observe(snapshot);
            }
        }

        void CountAccepted(const std::shared_ptr<NavigationBakeJobDetail::SharedState> &state) {
            auto lock = state->Lock();
            ++state->snapshot.acceptedChildJobs;
            ++state->snapshot.revision;
        }

        void CountTerminal(const std::shared_ptr<NavigationBakeJobDetail::SharedState> &state, const std::size_t count) {
            auto lock = state->Lock();
            state->snapshot.terminalChildJobs += count;
            ++state->snapshot.revision;
        }

        /** @brief Counts every accepted child after the batch group drains, including unclaimed cancelled jobs. */
        struct TerminalCounter final {
            std::shared_ptr<NavigationBakeJobDetail::SharedState> state;
            std::size_t count{};

            explicit TerminalCounter(std::shared_ptr<NavigationBakeJobDetail::SharedState> sharedState) : state(std::move(sharedState)) {}

            TerminalCounter(const TerminalCounter &) = delete;
            TerminalCounter &operator=(const TerminalCounter &) = delete;

            ~TerminalCounter() {
                CountTerminal(state, count);
            }
        };

        /** @brief Executes one bake item and translates its typed cancellation into a job acknowledgement. */
        [[nodiscard]] Result<void> ExecuteBakeWork(const auto &work, const CancellationToken &cancellation) {
            if (cancellation.IsCancellationRequested())
                return JobCancelled(MakeError(NavigationErrors::BakeInputCancelled));
            Result<void> outcome = work(cancellation);
            if (outcome.HasError() && ErrorChainContains(outcome.ErrorValue(), NavigationErrors::BakeInputCancelled.domain,
                                                         NavigationErrors::BakeInputCancelled.code))
                return JobCancelled(outcome.ErrorValue());
            return outcome;
        }

        /** @brief Delivers the retained terminal checkpoint after store mutation, even when optional history delivery unwinds. */
        class TerminalCheckpointDelivery final {
        public:
            explicit TerminalCheckpointDelivery(std::shared_ptr<NavigationBakeJobDetail::SharedState> state) : state_(std::move(state)) {
                if (state_->observe) {
                    auto lock = state_->Lock();
                    snapshot_ = state_->snapshot;
                }
            }

            TerminalCheckpointDelivery(const TerminalCheckpointDelivery &) = delete;
            TerminalCheckpointDelivery &operator=(const TerminalCheckpointDelivery &) = delete;

            ~TerminalCheckpointDelivery() noexcept {
                if (state_->observe)
                    state_->observe(snapshot_);
            }

        private:
            std::shared_ptr<NavigationBakeJobDetail::SharedState> state_;
            NavigationBakeJobSnapshot snapshot_;
        };

        void Finish(const std::shared_ptr<NavigationBakeJobDetail::SharedState> &state, const NavigationBakeJobState terminal,
                    const std::optional<Error> &error = {}, const std::optional<NavigationBakeBudgetResource> limitingResource = {}) {
            OperationUpdate update;
            OperationId operation;
            {
                auto lock = state->Lock();
                if (state->snapshot.IsTerminal())
                    return;
                state->snapshot.state = terminal;
                state->snapshot.limitingResource = limitingResource;
                state->snapshot.terminalError = error;
                if (terminal == NavigationBakeJobState::Succeeded)
                    state->snapshot.completedWorkUnits = state->snapshot.totalWorkUnits;
                ++state->snapshot.revision;

                update.phase = terminal == NavigationBakeJobState::Succeeded ? "complete" : std::string{StageName(state->snapshot.stage)};
                update.progress = static_cast<float>(state->snapshot.Progress());
                update.error = error;
                operation = state->snapshot.operation;
            }
            switch (terminal) {
                case NavigationBakeJobState::Succeeded:
                    update.state = OperationState::Succeeded;
                    update.message = "Navigation bake completed";
                    break;
                case NavigationBakeJobState::Cancelled:
                    update.state = OperationState::Cancelled;
                    update.message = "Navigation bake cancelled after draining child jobs";
                    break;
                case NavigationBakeJobState::Failed:
                    update.state = OperationState::Failed;
                    update.message = limitingResource.has_value()
                                         ? "Navigation bake exceeded the " + std::string{ResourceName(*limitingResource)} + " budget"
                                         : "Navigation bake failed";
                    break;
                case NavigationBakeJobState::Queued:
                case NavigationBakeJobState::Running:
                    return;
            }
            const TerminalCheckpointDelivery checkpoint{state};
            static_cast<void>(state->operations->Update(operation, std::move(update)));
        }

        [[nodiscard]] Result<void> FinishUnexpectedException(const std::shared_ptr<NavigationBakeJobDetail::SharedState> &state) {
            auto error = MakeError(NavigationErrors::ProviderFailed, "Navigation bake stage threw an exception.");
            if (state->publicationReceipt && state->publicationReceipt->IsCommitted()) {
                Finish(state, NavigationBakeJobState::Succeeded, error);
                return Result<void>::Success();
            }
            Finish(state, NavigationBakeJobState::Failed, error);
            return Result<void>::Failure(std::move(error));
        }

        struct BatchResult final {
            std::size_t nextIndex{};
            std::uint64_t workUnits{};
        };

        [[nodiscard]] Result<BatchResult> ExecuteBatch(const std::shared_ptr<NavigationBakeJobDetail::SharedState> &state, JobSystem &jobs,
                                                       NavigationBakeJobDescriptor &descriptor, std::size_t cursor, const std::size_t end) {
            // Group destruction precedes counting, so exceptional admission paths also account for drained children.
            TerminalCounter terminal{state};
            TaskGroup group(jobs, TaskGroupFailurePolicy::FailFast, state->cancellation->Token());
            std::uint64_t residentBytes{};
            std::uint64_t workUnits{};
            std::size_t batchSize{};
            while (cursor != end && batchSize < descriptor.budget.maximumConcurrentJobs &&
                   descriptor.work[cursor].residentBytes <= descriptor.budget.maximumResidentBytes - residentBytes) {
                auto &item = descriptor.work[cursor];
                auto work = std::move(item.execute);
                if (auto child = group.Spawn({},
                                             [work = std::move(work)](const CancellationToken &cancellation) {
                    return ExecuteBakeWork(work, cancellation);
                });
                    child.HasError()) {
                    group.RequestCancel();
                    static_cast<void>(
                        group.Join(JoinOptions{.waitPolicy = WaitPolicy::WorkerOnly, .timeout = descriptor.budget.childDrainTimeout}));
                    static_cast<void>(group.Join());
                    return BakeFailure<BatchResult>(NavigationErrors::BakeJobAdmissionRejected);
                }
                CountAccepted(state);
                ++terminal.count;
                residentBytes += item.residentBytes;
                workUnits += item.workUnits;
                ++cursor;
                ++batchSize;
            }

            if (const auto joined =
                    group.Join(JoinOptions{.waitPolicy = WaitPolicy::WorkerOnly, .timeout = descriptor.budget.childDrainTimeout});
                joined.HasError()) {
                // A deadline ends useful work, never the ownership of still-running callbacks. Drain on this worker.
                group.RequestCancel();
                static_cast<void>(group.Join());
                return Result<BatchResult>::Failure(joined.ErrorValue());
            }
            return Result<BatchResult>::Success({.nextIndex = cursor, .workUnits = workUnits});
        }

        [[nodiscard]] Result<void> FinishBatchFailure(const std::shared_ptr<NavigationBakeJobDetail::SharedState> &state,
                                                      const Error &error) {
            if (IsJobCancelled(error) ||
                ErrorChainContains(error, NavigationErrors::BakeInputCancelled.domain, NavigationErrors::BakeInputCancelled.code) ||
                ErrorChainContains(error, NavigationErrors::BakeInputStale.domain, NavigationErrors::BakeInputStale.code) ||
                ErrorChainContains(error, NavigationErrors::SourceGeometryStale.domain, NavigationErrors::SourceGeometryStale.code)) {
                Finish(state, NavigationBakeJobState::Cancelled, error);
                return IsJobCancelled(error) ? Result<void>::Failure(error) : JobCancelled(error);
            }
            Finish(state, NavigationBakeJobState::Failed, error);
            return Result<void>::Failure(error);
        }

        [[nodiscard]] Result<void> ExecutePipeline(const std::shared_ptr<NavigationBakeJobDetail::SharedState> &state, JobSystem &jobs,
                                                   NavigationBakeJobDescriptor descriptor) {
            std::uint64_t completedUnits{};
            for (const auto stage : Stages) {
                auto cursor = static_cast<std::size_t>(
                    std::ranges::distance(descriptor.work.begin(),
                                          std::ranges::find(descriptor.work, stage, &NavigationBakeWorkItem::stage)));
                if (cursor == descriptor.work.size())
                    continue;
                PublishProgress(state, stage, completedUnits);
                const auto last = static_cast<std::size_t>(
                    std::ranges::distance(descriptor.work.begin(),
                                          std::ranges::find_if(descriptor.work.begin() + static_cast<std::ptrdiff_t>(cursor),
                                                               descriptor.work.end(), [stage](const auto &item) {
                    return item.stage != stage;
                })));
                while (cursor != last) {
                    if (state->cancellation->Token().IsCancellationRequested()) {
                        auto error = MakeError(NavigationErrors::BakeInputCancelled);
                        Finish(state, NavigationBakeJobState::Cancelled, error);
                        return JobCancelled(std::move(error));
                    }
                    auto batch = ExecuteBatch(state, jobs, descriptor, cursor, last);
                    if (stage == NavigationBakeJobStage::Publication && state->publicationReceipt &&
                        state->publicationReceipt->IsCommitted()) {
                        Finish(state, NavigationBakeJobState::Succeeded,
                               batch.HasError() ? std::optional{batch.ErrorValue()} : std::nullopt);
                        return Result<void>::Success();
                    }
                    if (batch.HasError())
                        return FinishBatchFailure(state, batch.ErrorValue());
                    cursor = batch.Value().nextIndex;
                    completedUnits += batch.Value().workUnits;
                    PublishProgress(state, stage, completedUnits);
                }
            }
            if (state->publicationReceipt) {
                auto error = MakeError(NavigationErrors::BakeJobInvalid, "Publication completed without a committed receipt.");
                Finish(state, NavigationBakeJobState::Failed, error);
                return Result<void>::Failure(std::move(error));
            }
            Finish(state, NavigationBakeJobState::Succeeded);
            return Result<void>::Success();
        }

        /** @brief Preserves an owned queued operation or admits one cancellable coordinator record. */
        [[nodiscard]] std::optional<OperationId> AdmitOperation(OperationStore &operations, const NavigationBakeJobDescriptor &descriptor,
                                                                const std::shared_ptr<CancellationSource> &cancellation) {
            const auto kind =
                descriptor.execution == NavigationBakeExecutionMode::ValidateOnly ? OperationKind::Validation : OperationKind::Cook;
            if (descriptor.queuedOperation.has_value()) {
                if (const auto snapshot = operations.SnapshotIfChanged(0);
                    !snapshot || !std::ranges::any_of(snapshot->operations, [&descriptor, kind](const auto &record) {
                    return record.id == *descriptor.queuedOperation && record.kind == kind &&
                           (record.state == OperationState::Queued || record.state == OperationState::Cancelling);
                }))
                    return std::nullopt;
                return descriptor.queuedOperation;
            }
            return operations.Begin(OperationDescriptor{.kind = kind,
                                                        .title = descriptor.title,
                                                        .phase = "queued",
                                                        .message = "Navigation bake queued",
                                                        .progress = 0.0F,
                                                        .cancellable = true,
                                                        .requestCancel = [cancellation] {
                cancellation->RequestCancellation();
            }});
        }
    }  // namespace

    /** @copydoc NavigationBakePublicationReceipt::RecordCommitted */
    void NavigationBakePublicationReceipt::RecordCommitted() noexcept {
        committed_.store(true);
    }

    /** @copydoc NavigationBakePublicationReceipt::IsCommitted */
    bool NavigationBakePublicationReceipt::IsCommitted() const noexcept {
        return committed_.load();
    }

    /** @copydoc NavigationBakeJobSnapshot::IsTerminal */
    bool NavigationBakeJobSnapshot::IsTerminal() const noexcept {
        using enum NavigationBakeJobState;
        return state == Succeeded || state == Failed || state == Cancelled;
    }

    /** @copydoc NavigationBakeJobSnapshot::Progress */
    double NavigationBakeJobSnapshot::Progress() const noexcept {
        return totalWorkUnits == 0 ? 0.0 : std::min(1.0, static_cast<double>(completedWorkUnits) / static_cast<double>(totalWorkUnits));
    }

    NavigationBakeJobHandle::NavigationBakeJobHandle(std::shared_ptr<NavigationBakeJobDetail::SharedState> state) noexcept
        : state_(std::move(state)) {}

    /** @copydoc NavigationBakeJobHandle::IsValid */
    bool NavigationBakeJobHandle::IsValid() const noexcept {
        return static_cast<bool>(state_);
    }

    /** @copydoc NavigationBakeJobHandle::Id */
    OperationId NavigationBakeJobHandle::Id() const noexcept {
        if (!state_)
            return {};
        auto lock = state_->Lock();
        return state_->snapshot.operation;
    }

    /** @copydoc NavigationBakeJobHandle::Snapshot */
    std::optional<NavigationBakeJobSnapshot> NavigationBakeJobHandle::Snapshot() const {
        if (!state_)
            return std::nullopt;
        auto lock = state_->Lock();
        return state_->snapshot;
    }

    /** @copydoc NavigationBakeJobHandle::RequestCancellation */
    bool NavigationBakeJobHandle::RequestCancellation() const noexcept {
        if (!state_)
            return false;
        state_->cancellation->RequestCancellation();
        return true;
    }

    /** @copydoc StartNavigationBakeJob */
    Result<NavigationBakeJobHandle> StartNavigationBakeJob(OperationStore &operations, JobSystem &jobs,
                                                           NavigationBakeJobDescriptor descriptor) {
        auto validation = Validate(descriptor);
        if (validation.HasError())
            return Result<NavigationBakeJobHandle>::Failure(validation.ErrorValue());

        auto cancellation = std::make_shared<CancellationSource>(descriptor.parentCancellation);
        const auto operation = AdmitOperation(operations, descriptor, cancellation);
        if (!operation.has_value())
            return BakeFailure<NavigationBakeJobHandle>(NavigationErrors::BakeJobAdmissionRejected);

        auto state = std::make_shared<NavigationBakeJobDetail::SharedState>();
        state->snapshot.operation = *operation;
        state->snapshot.execution = descriptor.execution;
        state->snapshot.totalWorkUnits = std::max<std::uint64_t>(1, validation.Value().totalWorkUnits);
        state->cancellation = std::move(cancellation);
        state->operations = &operations;
        state->publicationReceipt = descriptor.publicationReceipt;
        state->observe = descriptor.observe;
        NavigationBakeJobHandle handle{state};

        if (validation.Value().limitingResource.has_value()) {
            const auto resource = *validation.Value().limitingResource;
            auto error = MakeError(NavigationErrors::BakeJobBudgetExceeded,
                                   "Navigation bake exceeds the " + std::string{ResourceName(resource)} + " budget.");
            Finish(state, NavigationBakeJobState::Failed, error, resource);
            return Result<NavigationBakeJobHandle>::Success(std::move(handle));
        }

        // The coordinator record itself must run even when cancellation is already requested; otherwise the scheduler may
        // terminalize it before the callback can drain children and publish the application operation's terminal truth.
        JobDescriptor outerDescriptor{.operationId = *operation};
        if (auto submitted = jobs.SubmitResult(std::move(outerDescriptor),
                                               [state, &jobs, descriptor = std::move(descriptor)](const CancellationToken &) mutable {
            try {
                return ExecutePipeline(state, jobs, std::move(descriptor));
            } catch (const std::exception &) {
                return FinishUnexpectedException(state);
            } catch (...) {  // NOSONAR(cpp:S1181) Foreign callbacks may throw non-standard exceptions; contain the async boundary.
                return FinishUnexpectedException(state);
            }
        });
            submitted.HasError()) {
            Finish(state, NavigationBakeJobState::Failed, submitted.ErrorValue());
            return BakeFailure<NavigationBakeJobHandle>(NavigationErrors::BakeJobAdmissionRejected);
        }
        return Result<NavigationBakeJobHandle>::Success(std::move(handle));
    }
}  // namespace Horo::Navigation
