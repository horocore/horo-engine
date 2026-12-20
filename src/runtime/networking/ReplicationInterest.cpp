#include "Horo/Network/ReplicationInterest.h"

#include <algorithm>

namespace Horo::Network {
    namespace {
        /** @brief Merge identical reports. A pinned world cannot contain two generations of the same slot. */
        InterestResult CanonicalUnion(std::span<NetworkObjectId> objects, std::span<const InterestCost> costs, InterestQuery cut) noexcept {
            std::ranges::sort(objects);
            objects = objects.first(std::ranges::unique(objects).begin() - objects.begin());
            if (std::ranges::adjacent_find(objects, {}, &NetworkObjectId::Slot) != objects.end())
                return {InterestStatus::Invalid, {}, costs};
            return {InterestStatus::Complete, objects, costs, cut};
        }
    }  // namespace

    /** @copydoc InterestWriter::Active */
    bool InterestWriter::Active() noexcept {
        if (status_ != InterestStatus::Complete)
            return false;
        if (cancel_.stop_requested())
            status_ = InterestStatus::Cancelled;
        else if (revoked_.stop_requested())
            status_ = InterestStatus::Revoked;
        return status_ == InterestStatus::Complete;
    }

    /** @copydoc InterestWriter::Visit */
    bool InterestWriter::Visit() noexcept {
        if (!Active())
            return false;
        if (remaining_ == 0)
            status_ = InterestStatus::WorkLimit;
        else {
            --remaining_;
            ++cost_->visits;
            visited_ = true;
            return true;
        }
        return false;
    }

    /** @copydoc InterestWriter::Emit */
    bool InterestWriter::Emit(const NetworkObjectId object) noexcept {
        if (!Active())
            return false;
        if (!visited_ || !object.IsValid() || object.Epoch() != authority_)
            status_ = InterestStatus::Invalid;
        else if (count_ == storage_.size())
            status_ = InterestStatus::CandidateLimit;
        else {
            visited_ = false;
            storage_[count_++] = object;
            ++cost_->candidates;
            return true;
        }
        return false;
    }

    /** @copydoc InterestProviders::Register */
    InterestStatus InterestProviders::Register(const std::uint32_t id, const InterestQuery cut, const IInterestProjection &projection,
                                               std::stop_token revoked) noexcept {
        if (sealed_ || !id || !cut.session.IsValid() || !cut.authority.IsValid() || !cut.recipient.IsValid() || !cut.generation)
            return InterestStatus::Invalid;
        if (size_ && entries_.front().cut != cut)
            return InterestStatus::Stale;
        if (revoked.stop_requested())
            return InterestStatus::Revoked;
        if (size_ == Capacity)
            return InterestStatus::ProviderLimit;
        const auto entries = std::span(entries_).first(size_);
        auto at = std::ranges::lower_bound(entries, id, {}, &Entry::id);
        if (at != entries.end() && at->id == id)
            return InterestStatus::Invalid;
        const auto index = static_cast<std::size_t>(at - entries.begin());
        std::move_backward(entries_.begin() + index, entries_.begin() + size_, entries_.begin() + size_ + 1);
        entries_[index] = {id, cut, &projection, std::move(revoked)};
        ++size_;
        return InterestStatus::Complete;
    }

    /** @copydoc InterestProviders::Interruption */
    InterestStatus InterestProviders::Interruption(const std::stop_token &cancel) const noexcept {
        if (cancel.stop_requested())
            return InterestStatus::Cancelled;
        for (const auto &entry : std::span(entries_).first(size_))
            if (entry.revoked.stop_requested())
                return InterestStatus::Revoked;
        return InterestStatus::Complete;
    }

    /** @copydoc InterestProviders::Query */
    InterestResult InterestProviders::Query(const InterestQuery cut, const NetworkCountLimit visits, const NetworkCountLimit candidates,
                                            std::span<NetworkObjectId> scratch, std::stop_token cancel) noexcept {
        if (collecting_ || size_ == 0 || !visits.IsValid() || !candidates.IsValid() || scratch.size() < candidates.value)
            return {InterestStatus::Invalid, {}, {}};
        sealed_ = true;
        const auto entries = std::span(entries_).first(size_);
        if (entries.front().cut != cut)
            return {InterestStatus::Stale, {}, {}};
        InterestWriter writer(cut.authority, cancel, scratch.first(candidates.value), visits.value);
        collecting_ = true;
        std::size_t attempted = 0;
        // Rotate the first charge so a saturated reservation does not always exclude the same provider.
        const auto first = cut.tick % size_;
        for (std::size_t offset = 0; offset < size_; ++offset) {
            if (Interruption(cancel) != InterestStatus::Complete)
                break;
            const auto &entry = entries[(first + offset) % size_];
            auto &cost = costs_[attempted++];
            cost = {entry.id};
            writer.cost_ = &cost;
            writer.visited_ = false;
            writer.revoked_ = entry.revoked;
            const bool success = entry.projection->Collect(cut, writer);
            if (writer.status_ != InterestStatus::Complete)
                break;
            if (!success) {
                writer.status_ = InterestStatus::Failed;
                break;
            }
        }
        collecting_ = false;
        const auto costs = std::span(costs_).first(attempted);
        if (const auto status = Interruption(cancel); status != InterestStatus::Complete)
            return {status, {}, costs};
        if (writer.status_ != InterestStatus::Complete)
            return {writer.status_, {}, costs};
        const auto result = CanonicalUnion(scratch.first(writer.count_), costs, cut);
        if (const auto status = Interruption(cancel); status != InterestStatus::Complete)
            return {status, {}, costs};
        return result;
    }
}  // namespace Horo::Network
