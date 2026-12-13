#include "Horo/Runtime/Save/SaveRepositoryTimeline.h"

#include "Horo/Runtime/Save/SaveErrors.h"

#include <algorithm>
#include <limits>
#include <new>
#include <utility>

namespace Horo::Runtime {
    namespace {
        constexpr std::size_t MaximumNameBytes = 64;
        constexpr std::size_t MaximumRetiredTimelines = 64;

        bool ValidName(std::string_view name) noexcept {
            return !name.empty() && name.size() <= MaximumNameBytes && std::ranges::all_of(name, [](char c) {
                return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
            });
        }

        /** @brief Require an issued mutation outcome followed by a read at that exact cut. */
        bool Confirmed(SaveRepositoryRestoreEvidence evidence) noexcept {
            const auto &published = evidence.publication;
            const auto &page = evidence.readback;
            return published.status == SaveRepositoryStatus::Published && published.commit == SaveOperationCommitOutcome::Committed &&
                   published.head.IsValid() && published.head.revision > 1 && published.records.empty() && !published.next &&
                   page.status == SaveRepositoryStatus::Page && page.commit == SaveOperationCommitOutcome::NotCommitted &&
                   page.head == published.head;
        }

        /** @brief A page may contain unrelated records. Never select one of several contradictory marker claims. */
        const SaveRepositoryRecord *Marker(const SaveRepositoryResult &page, SaveRecordId checkpoint) noexcept {
            constexpr SaveRepositoryLimits limits;
            if (page.records.empty() || page.records.size() > limits.records)
                return nullptr;
            if (page.next && (page.next->head != page.head || page.next->after != page.records.back().key))
                return nullptr;
            const SaveRepositoryKey key{SaveRepositoryKind::Checkpoint, checkpoint};
            const SaveRepositoryRecord *marker = nullptr;
            const SaveRepositoryKey *previous = nullptr;
            auto remaining = limits.payloadBytes;
            for (const auto &row : page.records) {
                if (row.key.kind > SaveRepositoryKind::Checkpoint || !row.key.id.IsValid() || !row.schema.IsValid() || row.bytes.empty() ||
                    row.bytes.size() > remaining || (previous && row.key <= *previous))
                    return nullptr;
                remaining -= row.bytes.size();
                if (row.key == key)
                    marker = &row;
                previous = &row.key;
            }
            return marker;
        }

        /** @brief Timeline IDs cannot be recycled into the same server partition after a rollback. */
        bool FreshBranch(const SaveRepositoryScope &active, SaveRepositoryScope branch, std::span<const SaveTimelineId> retired) noexcept {
            if (retired.size() > MaximumRetiredTimelines || active.timeline == branch.timeline)
                return false;
            for (std::size_t i = 0; i < retired.size(); ++i) {
                const auto id = retired[i];
                const auto earlier = retired.first(i);
                if (!id.IsValid() || id == branch.timeline || id == active.timeline || std::ranges::find(earlier, id) != earlier.end())
                    return false;
            }
            branch.timeline = active.timeline;
            return branch == active;
        }

        bool Supported(SaveRepositoryCapability capability) noexcept {
            return capability == SaveRepositoryCapability::Volatile || capability == SaveRepositoryCapability::Durable;
        }
    }  // namespace

    /** @copydoc SaveRepositoryTimeline::Prepare */
    Result<SaveRepositoryTimeline> SaveRepositoryTimeline::Prepare(std::string_view name, SaveRecordId checkpoint,
                                                                   SaveRepositoryHead expected, SaveRepositoryRestoreEvidence source,
                                                                   SaveRepositoryRestoreEvidence branch,
                                                                   std::span<const SaveTimelineId> retired) {
        using Plan = Result<SaveRepositoryTimeline>;
        if (!ValidName(name) || !checkpoint.IsValid() || !expected.IsValid())
            return Plan::Failure(MakeError(SaveErrors::IdentityInvalid));
        if (!Confirmed(source) || !Confirmed(branch))
            return Plan::Failure(MakeError(SaveErrors::CompletionInvalid));
        const auto origin = source.publication.head;
        const auto replacement = branch.publication.head;
        if (origin.scope != expected.scope || origin.epoch > expected.epoch || origin.revision > expected.revision ||
            expected.epoch == std::numeric_limits<std::uint64_t>::max() || !FreshBranch(expected.scope, replacement.scope, retired))
            return Plan::Failure(MakeError(SaveErrors::GenerationStale));
        const auto *original = Marker(source.readback, checkpoint);
        const auto *copy = Marker(branch.readback, checkpoint);
        if (!original || !copy || original->schema != copy->schema || original->bytes != copy->bytes)
            return Plan::Failure(MakeError(SaveErrors::ArchiveContentHashMismatch));
        if (source.canonicalState == Sha256Digest{} || source.canonicalState != branch.canonicalState)
            return Plan::Failure(MakeError(SaveErrors::CanonicalStateHashMismatch));
        try {
            SaveRepositoryTimeline plan;
            plan.name_ = name;
            plan.checkpoint_ = checkpoint;
            plan.source_ = origin;
            plan.expected_ = expected;
            plan.branch_ = replacement;
            plan.schema_ = original->schema;
            plan.markerDigest_ = ComputeSha256(original->bytes);
            plan.canonicalState_ = source.canonicalState;
            return Plan::Success(std::move(plan));
        } catch (const std::bad_alloc &) {
            return Plan::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        }
    }

    /** @copydoc SaveRepositoryTimeline::PlanPromotion */
    Result<SaveRepositoryPromotion> SaveRepositoryTimeline::PlanPromotion(SaveRepositoryRollbackDecision decision,
                                                                          SaveRepositoryHealth prior,
                                                                          SaveRepositoryHealth candidate) const {
        using Promotion = Result<SaveRepositoryPromotion>;
        if (name_.empty() || !decision.actor.IsValid() || !decision.mutation.IsValid() || decision.checkpoint != checkpoint_)
            return Promotion::Failure(MakeError(SaveErrors::IdentityInvalid));
        if (!Supported(prior.capability) || !Supported(candidate.capability) || candidate.capability < prior.capability)
            return Promotion::Failure(MakeError(SaveErrors::PolicyCapabilityUnsupported));
        auto fenced = expected_;
        ++fenced.epoch;
        if (decision.expected != expected_ || decision.replacement != branch_ || prior.head != fenced || candidate.head != branch_)
            return Promotion::Failure(MakeError(SaveErrors::GenerationStale));
        if (prior.accepting || !candidate.accepting || prior.outstanding != 0 || candidate.outstanding != 0)
            return Promotion::Failure(MakeError(SaveErrors::LifecycleUnavailable));
        return Promotion::Success({decision, source_, fenced, schema_, markerDigest_, canonicalState_});
    }

    /** @copydoc SaveRepositoryPromotion::AllowsCommands */
    bool SaveRepositoryPromotion::AllowsCommands(SaveRepositoryHead current, SaveRepositoryHead expected,
                                                 SaveRepositoryResyncReceipt receipt) const noexcept {
        const auto &selected = decision.replacement;
        const auto &acknowledged = receipt.synchronized;
        // A resync remains valid across ordinary writes. Each command still pins the current revision.
        return selected.IsValid() && current.IsValid() && expected == current && decision.mutation.IsValid() &&
               receipt.promotion == decision.mutation && current.scope == selected.scope && current.epoch >= selected.epoch &&
               acknowledged.scope == current.scope && acknowledged.epoch == current.epoch && acknowledged.revision >= selected.revision &&
               acknowledged.revision <= current.revision;
    }
}  // namespace Horo::Runtime
