#include "Horo/Editor/PCGPreviewSession.h"

#include "Horo/Editor/PCGPreviewOverlay.h"
#include "Horo/Foundation/JobSystem.h"

#include <algorithm>
#include <limits>
#include <mutex>
#include <thread>

namespace Horo::Editor {
    namespace {
        /** @brief Uses the document's closed failure vocabulary without erasing worker causes. */
        template <typename T> Result<T> Reject(PCGDocumentCommandFailureReason reason) {
            return Result<T>::Failure(MakeError(PCGDocumentError(reason)));
        }

        /** @brief Captures logical currentness independently from provider memory ownership. */
        PCGPreviewFence Fence(const PCGDocumentSnapshot &document, const PCG::PCGSpatialSnapshot &spatial) {
            const auto &provider = spatial.Provenance();
            return {document.session, document.revision, document.catalogRevision,         document.state, spatial.Id(), provider.provider,
                    provider.source,  provider.revision, spatial.Coordinates().originEpoch};
        }

        /** @brief Composes an operation-private registry from the captured executable catalog and exact source. */
        Result<PCG::PCGRegistrySnapshot> Registry(const PCGPreviewRequest &request) {
            using namespace PCG;
            auto created = PCGRegistry::Create(PCGRegistryInstanceId::Create(request.evaluation.world.Value()).Value(),
                                               request.catalog.Capabilities());
            if (created.HasError())
                return Result<PCGRegistrySnapshot>::Failure(created.ErrorValue());
            auto registry = std::move(created).Value();
            for (const auto &entry : request.catalog.Nodes()) {
                auto registered =
                    registry.RegisterNodeRuntime({entry.type, entry.runtimeContractVersion, entry.determinism, entry.requiredCapabilities});
                if (registered.HasError())
                    return Result<PCGRegistrySnapshot>::Failure(registered.ErrorValue());
            }
            PCGGraphDescriptor descriptor{.generation = request.document.source->Data().generation};
            for (const auto &node : request.document.source->Data().nodes)
                descriptor.nodes.push_back({node.id, node.type});
            if (auto registered = registry.RegisterGraph(std::move(descriptor)); registered.HasError())
                return Result<PCGRegistrySnapshot>::Failure(registered.ErrorValue());
            return registry.Snapshot();
        }

        /** @brief Performs ordinary transient validation/cook against the captured source; no plan is durably published. */
        Result<PCG::PCGCookedPlan> Cook(const PCGPreviewRequest &request) {
            using namespace PCG;
            const auto snapshot = Registry(request);
            if (snapshot.HasError())
                return Result<PCGCookedPlan>::Failure(snapshot.ErrorValue());
            const std::array capabilities{PCGCapability::EditorPreview};
            const auto required = PCGCapabilitySet::Create(capabilities).Value();
            const auto validated = ValidatePCGGraph(*request.document.source, snapshot.Value(), required);
            if (validated.HasError())
                return Result<PCGCookedPlan>::Failure(validated.ErrorValue());
            return CompilePCGGraph(*request.document.source, validated.Value(), snapshot.Value(), request.catalog, required);
        }

        /** @brief Builds finite shapes for every ordinary cooked point output in the plan's canonical order. */
        std::vector<PCG::PCGPointOutputBound> Bounds(const PCG::PCGCookedPlan &plan, const PCGPreviewRequest &request) {
            std::vector<PCG::PCGPointOutputBound> bounds;
            for (std::size_t index = 0; index < plan.Nodes().size(); ++index)
                for (const auto &pin : plan.Nodes()[index].pins)
                    if (pin.direction == PCG::PCGPinDirection::Output && pin.type == PCG::PCGPinType::PointSet)
                        bounds.emplace_back(static_cast<std::uint32_t>(index), pin.id, request.schema, request.maximumPointsPerOutput);
            return bounds;
        }

        /** @brief A shared pointer may alias the same address through a different publication owner. */
        bool SameSource(const std::weak_ptr<const PCG::PCGGraphAsset> &captured,
                        const std::shared_ptr<const PCG::PCGGraphAsset> &current) noexcept {
            return current && !captured.owner_before(current) && !current.owner_before(captured) && captured.lock() == current;
        }

        /** @brief One transient compilation. Source identity is weak and the plan owns its exact executable catalog. */
        struct PreviewPlan final {
            DocumentSessionId session;
            Assets::AssetId asset;
            std::uint64_t catalogRevision{};
            Sha256Digest state;
            std::weak_ptr<const PCG::PCGGraphAsset> source;
            PCG::PCGCookedPlan plan;
            Sha256Digest digest;

            /** @brief Only immutable compile inputs participate. All provider values and overrides are evaluated afresh. */
            bool Matches(const PCGPreviewRequest &request) const noexcept {
                const auto &document = request.document;
                return session == document.session && asset == document.asset && catalogRevision == document.catalogRevision &&
                       state == document.state && SameSource(source, document.source) &&
                       plan.Catalog().SharesPublication(request.catalog) && plan.Generation() == document.source->Data().generation;
            }
        };

        using PlanLease = std::shared_ptr<const PreviewPlan>;

        /** @brief Computes integrity evidence only on the background lane. */
        Sha256Digest PlanDigest(const PCG::PCGCookedPlan &plan) noexcept {
            return ComputeSha256(std::as_bytes(plan.CanonicalBytes()));
        }

        /** @brief Compiles or checks a captured plan before building any evaluation output. */
        Result<PlanLease> PreparePlan(const PCGPreviewRequest &request, PlanLease previous) {
            if (previous && previous->Matches(request) && previous->digest == PlanDigest(previous->plan))
                return Result<PlanLease>::Success(std::move(previous));
            auto cooked = Cook(request);
            if (cooked.HasError())
                return Result<PlanLease>::Failure(cooked.ErrorValue());
            const auto &document = request.document;
            const auto digest = PlanDigest(cooked.Value());
            return Result<PlanLease>::Success(std::make_shared<const PreviewPlan>(document.session, document.asset,
                                                                                  document.catalogRevision, document.state, document.source,
                                                                                  std::move(cooked).Value(), digest));
        }

        /** @brief Atomic publication candidate assembled entirely on the worker. */
        struct PreviewResult final {
            PlanLease plan;
            PCG::PCGCpuCandidate candidate;
        };

        /** @brief Rebuilds all evaluation-specific bounds and provenance even on a compilation hit. */
        Result<PreviewResult> Evaluate(const PCGPreviewRequest &request, const CancellationToken &cancellation, PlanLease previous) {
            if (cancellation.IsCancellationRequested())
                return Reject<PreviewResult>(PCGDocumentCommandFailureReason::Cancelled);
            auto prepared = PreparePlan(request, std::move(previous));
            if (prepared.HasError())
                return Result<PreviewResult>::Failure(prepared.ErrorValue());
            if (cancellation.IsCancellationRequested())
                return Reject<PreviewResult>(PCGDocumentCommandFailureReason::Cancelled);
            const auto &plan = prepared.Value()->plan;
            const auto bounds = Bounds(plan, request);
            auto evaluated = PCG::EvaluatePCGCpu(plan, request.spatial, bounds, request.inputs, request.evaluation,
                                                 PCG::PCGCpuAdmission::Accepting, cancellation);
            if (evaluated.HasError())
                return Result<PreviewResult>::Failure(evaluated.ErrorValue());
            return Result<PreviewResult>::Success({std::move(prepared).Value(), std::move(evaluated).Value()});
        }

        /** @brief Checks the exact immutable document owner independently from executable/provider memory. */
        bool ValidDocument(const PCGDocumentSnapshot &document) {
            return document.source && document.source.use_count() != 0 && document.asset.IsValid() && document.session.IsValid() &&
                   document.revision != 0 && document.catalogRevision != 0;
        }

        /** @brief Checks the closed worker envelope before an older accepted intent is superseded. */
        bool ValidCapture(const PCGPreviewRequest &request) {
            return request.spatial.IsValid() && request.catalog.IsValid() && request.schema && request.maximumPointsPerOutput > 0 &&
                   request.maximumPointsPerOutput <= 65'536 && request.inputs.size() <= 1024 &&
                   request.catalog.Capabilities().granted.Contains(PCG::PCGCapability::EditorPreview);
        }

        /** @brief Checks immutable host session admission separately from per-request source validation. */
        bool ValidSession(PCG::PCGWorldId world, std::size_t maximumDrawPoints) {
            return world.IsValid() && maximumDrawPoints > 0 && maximumDrawPoints <= 65'536;
        }

        /** @brief Tests currentness without treating a retained lease as publication authority. */
        bool Matches(const PCGPreviewFence &fence, const PCGPreviewFence *current) {
            return current && fence == *current;
        }
    }  // namespace

    struct PCGPreviewSession::State final {
        /** @brief One cross-thread mailbox. Only result is shared; its mutex is never held during work, wait or callbacks. */
        struct Mailbox final {
            std::mutex mutex;
            std::optional<PreviewResult> result;
        };

        struct Pending final {
            std::uint64_t id;
            PCGPreviewFence fence;
            PCGPreviewRequest request;
        };

        struct Active final {
            std::uint64_t id;
            PCGPreviewFence fence;
            JobHandle job;
            std::shared_ptr<Mailbox> mailbox;
        };

        JobSystem &jobs;
        PCG::PCGWorldId world;
        std::size_t maximumDrawPoints;
        std::thread::id owner{std::this_thread::get_id()};
        std::optional<Pending> pending;
        std::optional<Active> active;
        PCGPreviewSnapshot view;
        PlanLease lastPlan;
        std::vector<std::weak_ptr<const PCGPreviewOverlay>> retained;
        Assets::AssetId currentAsset;
        std::weak_ptr<const PCG::PCGGraphAsset> currentSource;
        PCG::PCGSpatialSnapshot::PublicationWitness currentSpatial;
        CancellationToken currentCancellation;
        bool closed{};
    };

    /** @copydoc PCGPreviewSession::PCGPreviewSession */
    PCGPreviewSession::PCGPreviewSession(JobSystem &jobs, PCG::PCGWorldId world, std::size_t maximumDrawPoints)
        : state_(std::make_unique<State>(State{.jobs = jobs, .world = world, .maximumDrawPoints = maximumDrawPoints})) {
        state_->retained.reserve(16);
    }

    PCGPreviewSession::~PCGPreviewSession() {
        if (state_->active) {
            static_cast<void>(state_->active->job.RequestCancel());
            // Lifecycle fallback only: never detach a worker or release its immutable capture before termination.
            static_cast<void>(state_->active->job.Wait());
        }
    }

    /** @copydoc PCGPreviewSession::CheckAccess */
    Result<void> PCGPreviewSession::CheckAccess() const {
        if (state_->owner != std::this_thread::get_id())
            return Reject<void>(PCGDocumentCommandFailureReason::WrongThread);
        return Result<void>::Success();
    }

    /** @copydoc PCGPreviewSession::Request */
    Result<std::uint64_t> PCGPreviewSession::Request(PCGPreviewRequest request) {
        if (auto access = CheckAccess(); access.HasError())
            return Result<std::uint64_t>::Failure(access.ErrorValue());
        if (state_->closed)
            return Reject<std::uint64_t>(PCGDocumentCommandFailureReason::Closed);
        if (!ValidSession(state_->world, state_->maximumDrawPoints) || !ValidDocument(request.document) || !ValidCapture(request))
            return Reject<std::uint64_t>(PCGDocumentCommandFailureReason::Invalid);
        if (request.cancellation.IsCancellationRequested())
            return Reject<std::uint64_t>(PCGDocumentCommandFailureReason::Cancelled);
        if (state_->view.request == std::numeric_limits<std::uint64_t>::max())
            return Reject<std::uint64_t>(PCGDocumentCommandFailureReason::Exhausted);
        std::erase_if(state_->retained, [](const auto &lease) {
            return lease.expired();
        });
        if (state_->retained.size() >= 16)
            return Reject<std::uint64_t>(PCGDocumentCommandFailureReason::Limit);
        request.evaluation.world = state_->world;
        request.evaluation.jobs = nullptr;
        request.evaluation.workers = 1;        // One background CPU job; no nested scheduler borrows or runtime time slicing.
        request.evaluation.retainedBytes = 0;  // Recomputed from outstanding immutable overlay leases at submission.
        request.evaluation.grantedCapabilities = request.catalog.Capabilities().granted;
        const auto fence = Fence(request.document, request.spatial);
        State::Pending pending{state_->view.request + 1, fence, std::move(request)};
        if (state_->active)
            static_cast<void>(state_->active->job.RequestCancel());
        state_->currentAsset = pending.request.document.asset;
        state_->currentSource = pending.request.document.source;
        state_->currentSpatial = pending.request.spatial.ObservePublication();
        state_->currentCancellation = pending.request.cancellation;
        state_->pending = std::move(pending);
        state_->view = {.phase = PCGPreviewPhase::Evaluating, .request = state_->pending->id};
        return Result<std::uint64_t>::Success(state_->view.request);
    }

    /** @copydoc PCGPreviewSession::StartPending */
    Result<void> PCGPreviewSession::StartPending() {
        auto &pending = *state_->pending;
        const auto reusable = state_->lastPlan && state_->lastPlan->Matches(pending.request) ? state_->lastPlan : PlanLease{};
        // A hit is already charged by the evaluator. A miss overlaps the last accepted plan until owner publication.
        std::size_t retainedBytes = 0;
        if (state_->lastPlan && !reusable) {
            const auto &prior = state_->lastPlan->plan;
            retainedBytes = prior.CanonicalBytes().size() + prior.Catalog().ResidentBytes();
        }
        for (const auto &lease : state_->retained) {
            if (const auto overlay = lease.lock()) {
                const auto bytes = overlay->candidate.ReservedBytes();
                if (bytes > std::numeric_limits<std::size_t>::max() - retainedBytes) {
                    state_->pending.reset();
                    state_->view.phase = PCGPreviewPhase::Failed;
                    state_->view.error = MakeError(PCGDocumentError(PCGDocumentCommandFailureReason::Limit));
                    return Result<void>::Failure(*state_->view.error);
                }
                retainedBytes += bytes;
            }
        }
        pending.request.evaluation.retainedBytes = retainedBytes;
        auto mailbox = std::make_shared<State::Mailbox>();
        const auto parent = pending.request.cancellation;
        // Move the immutable capture into a shared const root before submission; no worker retains the session.
        auto capture = std::make_shared<const PCGPreviewRequest>(std::move(pending.request));
        auto submitted = state_->jobs.SubmitResult({.parentCancellation = parent, .priority = JobPriority::Background},
                                                   [capture, mailbox, reusable](const CancellationToken &token) {
            auto evaluated = Evaluate(*capture, token, reusable);
            if (token.IsCancellationRequested())
                return JobCancelled();
            if (evaluated.HasError())
                return Result<void>::Failure(evaluated.ErrorValue());
            std::lock_guard lock(mailbox->mutex);
            mailbox->result = std::move(evaluated).Value();
            return Result<void>::Success();
        });
        if (submitted.HasError()) {
            state_->pending.reset();
            state_->view.phase = PCGPreviewPhase::Failed;
            state_->view.error = submitted.ErrorValue();
            return Result<void>::Failure(submitted.ErrorValue());
        }
        state_->active = State::Active{pending.id, pending.fence, std::move(submitted).Value(), std::move(mailbox)};
        state_->pending.reset();
        return Result<void>::Success();
    }

    /** @copydoc PCGPreviewSession::Obsolete */
    bool PCGPreviewSession::Obsolete(const PCGPreviewFence *current) const {
        if (state_->currentCancellation.IsCancellationRequested())
            return true;
        if (state_->pending && !Matches(state_->pending->fence, current))
            return true;
        if (state_->active && state_->active->id == state_->view.request && !Matches(state_->active->fence, current))
            return true;
        return state_->view.overlay && !Matches(state_->view.overlay->fence, current);
    }

    /** @copydoc PCGPreviewSession::CanPublish */
    bool PCGPreviewSession::CanPublish(const PCGPreviewFence *current) const {
        return !state_->closed && !state_->pending && state_->active->id == state_->view.request &&
               state_->view.phase == PCGPreviewPhase::Evaluating && Matches(state_->active->fence, current);
    }

    /** @copydoc PCGPreviewSession::CompleteActive */
    void PCGPreviewSession::CompleteActive(const PCGPreviewFence *current) {
        if (!state_->active)
            return;
        const auto &active = *state_->active;
        const auto job = active.job.Snapshot();
        if (!job || !job->terminalResult)
            return;
        if (CanPublish(current)) {
            state_->view.error = job->terminalResult->error;
            if (job->state == JobState::Succeeded)
                state_->view.phase = PCGPreviewPhase::Ready;
            else if (job->state == JobState::Cancelled)
                state_->view.phase = PCGPreviewPhase::Cancelled;
            else
                state_->view.phase = PCGPreviewPhase::Failed;
            std::lock_guard lock(active.mailbox->mutex);
            if (state_->view.phase == PCGPreviewPhase::Ready && active.mailbox->result) {
                auto &result = *active.mailbox->result;
                state_->view.overlay = std::make_shared<const PCGPreviewOverlay>(active.id, active.fence, std::move(result.candidate));
                state_->retained.push_back(state_->view.overlay);
                state_->view.reusedPlan = state_->lastPlan == result.plan;
                state_->lastPlan = std::move(result.plan);
            }
        }
        state_->active.reset();
    }

    /** @copydoc PCGPreviewSession::Advance */
    Result<PCGPreviewSnapshot> PCGPreviewSession::Advance(const PCGDocumentSnapshot *document, const PCG::PCGSpatialSnapshot *spatial) {
        if (auto access = CheckAccess(); access.HasError())
            return Result<PCGPreviewSnapshot>::Failure(access.ErrorValue());
        // An identical state hash and revision do not authorize a different immutable source root.
        const bool sameSource = document && state_->currentAsset == document->asset && SameSource(state_->currentSource, document->source);
        if (!sameSource || (state_->lastPlan && state_->lastPlan->session != document->session))
            state_->lastPlan.reset();
        const bool sameSpatial = spatial && state_->currentSpatial.Matches(*spatial);
        const auto current = sameSource && sameSpatial ? std::optional{Fence(*document, *spatial)} : std::nullopt;
        const auto *fence = current ? &*current : nullptr;
        if (Obsolete(fence))
            static_cast<void>(Cancel());
        CompleteActive(fence);
        if (!state_->active && state_->pending && !state_->closed)
            static_cast<void>(StartPending());
        return Result<PCGPreviewSnapshot>::Success(state_->view);
    }

    /** @copydoc PCGPreviewSession::Cancel */
    Result<void> PCGPreviewSession::Cancel() {
        if (auto access = CheckAccess(); access.HasError())
            return access;
        if (state_->active)
            static_cast<void>(state_->active->job.RequestCancel());
        state_->pending.reset();
        state_->view.overlay.reset();
        state_->view.reusedPlan = false;
        state_->view.error.reset();
        state_->view.phase = state_->closed ? PCGPreviewPhase::Closed : PCGPreviewPhase::Cancelled;
        return Result<void>::Success();
    }

    /** @copydoc PCGPreviewSession::Shutdown */
    Result<void> PCGPreviewSession::Shutdown(Duration timeout) {
        if (auto access = CheckAccess(); access.HasError())
            return access;
        if (timeout <= Duration{})
            return Reject<void>(PCGDocumentCommandFailureReason::Invalid);
        state_->closed = true;
        state_->lastPlan.reset();
        static_cast<void>(Cancel());
        if (state_->active) {
            auto waited = state_->active->job.Wait({WaitPolicy::OwnerThreadBlockAllowed, timeout});
            if (const auto job = state_->active->job.Snapshot(); !job || !job->terminalResult)
                return waited;
            state_->active.reset();
        }
        return Result<void>::Success();
    }

    /** @copydoc PCGPreviewSession::MaximumDrawPoints */
    std::size_t PCGPreviewSession::MaximumDrawPoints() const noexcept {
        return state_->maximumDrawPoints;
    }
}  // namespace Horo::Editor
