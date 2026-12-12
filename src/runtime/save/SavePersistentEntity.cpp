#include "Horo/Runtime/Save/SavePersistentEntity.h"

#include "Horo/Runtime/Save/SaveErrors.h"

#include <algorithm>
#include <limits>
#include <new>
#include <utility>

namespace Horo::Runtime {
    namespace {
        using Row = SavePersistentEntityRecord;
        using Change = SavePersistentEntityChange;
        using Cut = Result<SavePersistentEntitySnapshot>;
        using Transition = Result<Row>;
        constexpr auto LastGeneration = std::numeric_limits<std::uint64_t>::max();

        /** @brief The host may lower ceilings but cannot opt out of bounded staging. */
        bool ValidLimits(const SavePersistentEntityPolicy &policy) noexcept {
            constexpr SavePersistentEntityPolicy maximum;
            return policy.maximumRecords != 0 && policy.maximumRecords <= maximum.maximumRecords && policy.maximumTombstones != 0 &&
                   policy.maximumTombstones <= maximum.maximumTombstones && policy.maximumChanges != 0 &&
                   policy.maximumChanges <= maximum.maximumChanges;
        }

        /** @brief Only the complete resulting cut consumes deletion capacity, independent of input order. */
        bool Fits(std::span<const Row> rows, const SavePersistentEntityPolicy &policy) noexcept {
            if (rows.size() > policy.maximumRecords)
                return false;
            const auto deleted = std::ranges::count_if(rows, [](const Row &row) {
                return !row.owner;
            });
            return static_cast<std::size_t>(deleted) <= policy.maximumTombstones;
        }

        /** @brief Rejects incomplete and contradictory requests before consulting prior ownership. */
        bool ValidChange(const Change &change, const SaveRepositoryScope &scope) noexcept {
            using enum SaveEntityAction;
            if (!change.identity.IsValid() || (change.expectedOwner && !change.expectedOwner->IsValid()))
                return false;
            if (change.destination && (change.destination->scope != scope || !change.destination->owner.IsValid()))
                return false;
            switch (change.action) {
                case Create:
                    return !change.expectedOwner && change.expectedGeneration == 0 && change.destination;
                case Respawn:
                    return !change.expectedOwner && change.expectedGeneration != 0 && change.destination;
                case Transfer:
                    return change.expectedOwner && change.expectedGeneration != 0 && change.destination &&
                           change.destination->owner != *change.expectedOwner;
                case Delete:
                    return change.expectedOwner && change.expectedGeneration != 0 && !change.destination;
                default:
                    return false;
            }
        }

        /** @brief The old owner and incarnation are compared together. A tombstone remains an occupied identity. */
        Transition Advance(const Change &change, const Row *current, bool allowRespawn) {
            using enum SaveEntityAction;
            if (change.action == Create) {
                if (current)
                    return Transition::Failure(MakeError(SaveErrors::IdentityDuplicate));
                return Transition::Success({change.identity, 1, change.destination->owner});
            }
            if (!current || current->generation != change.expectedGeneration || current->owner != change.expectedOwner)
                return Transition::Failure(MakeError(SaveErrors::GenerationStale));
            auto next = *current;
            if (change.action == Respawn) {
                if (!allowRespawn)
                    return Transition::Failure(MakeError(SaveErrors::PolicyCapabilityUnsupported));
                if (next.generation == LastGeneration)
                    return Transition::Failure(MakeError(SaveErrors::LifecycleCapacityExceeded));
                ++next.generation;
            }
            if (change.destination)
                next.owner = change.destination->owner;
            else
                next.owner.reset();
            return Transition::Success(next);
        }
    }  // namespace

    /** @brief Shares an immutable complete cut across pinned readers. */
    SavePersistentEntitySnapshot::SavePersistentEntitySnapshot(SaveRepositoryHead head, SavePersistentEntityPolicy policy,
                                                               std::vector<Row> rows)
        : head_(head), policy_(policy), records_(std::make_shared<const std::vector<Row>>(std::move(rows))) {}

    /** @copydoc SavePersistentEntitySnapshot::Create */
    Result<SavePersistentEntitySnapshot> SavePersistentEntitySnapshot::Create(SaveRepositoryHead head, std::span<const Row> records,
                                                                              SavePersistentEntityPolicy policy) {
        if (!head.IsValid())
            return Cut::Failure(MakeError(SaveErrors::IdentityInvalid));
        if (!ValidLimits(policy))
            return Cut::Failure(MakeError(SaveErrors::PolicyInvalid));
        if (!Fits(records, policy))
            return Cut::Failure(MakeError(SaveErrors::LifecycleCapacityExceeded));
        try {
            std::vector<Row> sorted(records.begin(), records.end());
            std::ranges::sort(sorted, {}, &Row::identity);
            PersistentEntityId previous;
            for (const auto &row : sorted) {
                if (!row.identity.IsValid() || row.generation == 0 || (row.owner && !row.owner->IsValid()))
                    return Cut::Failure(MakeError(SaveErrors::IdentityInvalid));
                if (row.identity == previous)
                    return Cut::Failure(MakeError(SaveErrors::IdentityDuplicate));
                previous = row.identity;
            }
            return Cut::Success(SavePersistentEntitySnapshot(head, policy, std::move(sorted)));
        } catch (const std::bad_alloc &) {
            return Cut::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        }
    }

    /** @copydoc SavePersistentEntitySnapshot::Find */
    std::optional<SavePersistentEntityRecord> SavePersistentEntitySnapshot::Find(PersistentEntityId identity) const noexcept {
        const auto rows = Records();
        const auto found = std::ranges::lower_bound(rows, identity, {}, &Row::identity);
        if (found == rows.end() || found->identity != identity)
            return std::nullopt;
        return *found;
    }

    /** @copydoc SavePersistentEntitySnapshot::Apply */
    Result<SavePersistentEntitySnapshot> SavePersistentEntitySnapshot::Apply(SaveRepositoryHead expected,
                                                                             std::span<const Change> changes) const {
        if (!records_ || expected != head_)
            return Cut::Failure(MakeError(SaveErrors::GenerationStale));
        if (changes.empty())
            return Cut::Failure(MakeError(SaveErrors::OperationInvalid));
        if (changes.size() > policy_.maximumChanges || expected.revision == LastGeneration)
            return Cut::Failure(MakeError(SaveErrors::LifecycleCapacityExceeded));
        try {
            std::size_t creates{};
            std::vector<const Change *> ordered;
            ordered.reserve(changes.size());
            for (const auto &change : changes) {
                if (!ValidChange(change, expected.scope))
                    return Cut::Failure(MakeError(SaveErrors::IdentityInvalid));
                if (change.action == SaveEntityAction::Create)
                    ++creates;
                ordered.push_back(&change);
            }
            std::ranges::sort(ordered, {}, &Change::identity);
            if (std::ranges::adjacent_find(ordered, {}, &Change::identity) != ordered.end())
                return Cut::Failure(MakeError(SaveErrors::IdentityDuplicate));

            // Merge in one pass. Each prior row is either copied or replaced exactly once.
            if (creates > policy_.maximumRecords - records_->size())
                return Cut::Failure(MakeError(SaveErrors::LifecycleCapacityExceeded));
            std::vector<Row> next;
            next.reserve(records_->size() + creates);
            auto prior = records_->begin();
            const auto end = records_->end();
            for (const auto *change : ordered) {
                while (prior != end && prior->identity < change->identity)
                    next.push_back(*prior++);
                const bool present = prior != end && prior->identity == change->identity;
                const auto row = Advance(*change, present ? &*prior : nullptr, policy_.allowRespawn);
                if (row.HasError())
                    return Cut::Failure(row.ErrorValue());
                next.push_back(row.Value());
                if (present)
                    ++prior;
            }
            next.insert(next.end(), prior, end);
            if (!Fits(next, policy_))
                return Cut::Failure(MakeError(SaveErrors::LifecycleCapacityExceeded));
            ++expected.revision;
            return Cut::Success(SavePersistentEntitySnapshot(expected, policy_, std::move(next)));
        } catch (const std::bad_alloc &) {
            return Cut::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        }
    }
}  // namespace Horo::Runtime
